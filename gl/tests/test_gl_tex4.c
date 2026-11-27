/* SPDX-License-Identifier: MIT */
/* test_gl_tex4.c - four texture units (docs/history/plans/gl14-plan.md WP9) on the
 * host:
 *   - how many: GL_MAX_TEXTURE_UNITS 4 under GL_OPT_EXT_TEST (caps.c's
 *     pending row), 2 without it (the reported row, rule 1), at most
 *     gl_os.tex_units (gl32's GlTexUnits); glActiveTexture,
 *     glClientActiveTexture, glMultiTexCoord (the enums and the unit
 *     numbers) and the crossbar's sources refuse GL_TEXTUREi from that
 *     count on;
 *   - the state each of units 2 and 3 has of its own (binding,
 *     environment, enables, the texture matrix stack, current coordinates,
 *     coordinate generation) and its glGet answers by the active unit;
 *   - four environments chained (GL 1.1 3.8.10 four times; a unit that is
 *     off passes the colour on) through ffmap.c, the key builder and the
 *     generated pixel program in the interpreter, against table 3.11 and
 *     GL_EXT_texture_env_add's table; combine with the crossbar's sources
 *     GL_TEXTURE3 on unit 0 and GL_TEXTURE0 on unit 3 (3.8.13);
 *   - the draws: a TIC and TSC entry bound for samplers 0 to 3, the
 *     layouts (the compact one and the wide one of 72 bytes stay for
 *     draws on units 0 and 1, the wide4 one of 104 bytes for units 2 and
 *     3), each unit's coordinates fetched from immediate mode, its array
 *     or its current value, glArrayElement inside glBegin/glEnd, a q other
 *     than 1, the wide4 layout's most vertices;
 *   - the attribute stacks, display lists and the raster position over
 *     units 2 and 3. */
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

static s32 hw_of(u32 sem, u32 idx)
{
    u32 k;
    for (k = 0; gl_scr.vp && k < gl_scr.vp->info.ninput; k++)
        if (gl_scr.vp->info.in[k].sem == sem && gl_scr.vp->info.in[k].sem_index == idx) return (s32)gl_scr.vp->info.in[k].hw;
    return -1;
}

static void active(u32 u)
{
    X(ActiveTextureARB)(GL_TEXTURE0_ARB + u);
}

/* a 2 x 2 RGBA texture of colour b (name `name`) on unit u, enabled or not */
static void tex_on(u32 u, GLuint name, const u8 *b, int on)
{
    u8 px[16];
    u32 i;
    for (i = 0; i < 16; i++) px[i] = b[i & 3];
    active(u);
    G(BindTexture)(GL_TEXTURE_2D, name);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    if (on) G(Enable)(GL_TEXTURE_2D);
    else G(Disable)(GL_TEXTURE_2D);
    active(0);
}

static void units_off(void)
{
    u32 u;
    for (u = 0; u < GL_TEX_UNITS; u++) {
        active(u);
        G(Disable)(GL_TEXTURE_2D);
        G(Disable)(GL_TEXTURE_GEN_S);
        G(Disable)(GL_TEXTURE_GEN_T);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        G(MatrixMode)(GL_TEXTURE);
        G(LoadIdentity)();
        G(MatrixMode)(GL_MODELVIEW);
        X(MultiTexCoord4fARB)(GL_TEXTURE0_ARB + u, 0, 0, 0, 1);
        X(ClientActiveTextureARB)(GL_TEXTURE0_ARB + u);
        G(DisableClientState)(GL_TEXTURE_COORD_ARRAY);
    }
    active(0);
    X(ClientActiveTextureARB)(GL_TEXTURE0_ARB);
    CHECK(err() == GL_NO_ERROR);
}

/* the stride of the array bound for attribute a */
static u32 stride_of(s32 a)
{
    return a < 0 ? 0 : F.last[S3][NV50_3D_VERTEX_ARRAY_FETCH(a) / 4] & 0xfffu;
}

static int near4(const float *a, double x, double y, double z, double w)
{
    return fabs(a[0] - x) < 1e-6 && fabs(a[1] - y) < 1e-6 && fabs(a[2] - z) < 1e-6 && fabs(a[3] - w) < 1e-6;
}

/* ------------------------------------------------------------ how many, the errors */

static void units(void)
{
    GLint v = 0;
    GLfloat f[4];
    u32 k;
    G(GetIntegerv)(GL_MAX_TEXTURE_UNITS, &v);
    CHECK(v == 4 && gl_units() == 4 && err() == GL_NO_ERROR);
    for (k = 0; k < 4; k++) {
        active(k);
        X(ClientActiveTextureARB)(GL_TEXTURE0_ARB + k);
        CHECK(err() == GL_NO_ERROR && C->active_unit == k && C->client_unit == k);
        G(GetIntegerv)(GL_ACTIVE_TEXTURE, &v);
        CHECK(v == (GLint)(GL_TEXTURE0 + k));
        G(GetIntegerv)(GL_CLIENT_ACTIVE_TEXTURE, &v);
        CHECK(v == (GLint)(GL_TEXTURE0 + k));
        X(MultiTexCoord4fARB)(GL_TEXTURE0_ARB + k, (GLfloat)k + 1, (GLfloat)k + 2, (GLfloat)k + 3, (GLfloat)k + 4);
    }
    for (k = 0; k < 4; k++) {           /* GL_CURRENT_TEXTURE_COORDS: the active unit's */
        active(k);
        G(GetFloatv)(GL_CURRENT_TEXTURE_COORDS, f);
        CHECKF(f[0] == (GLfloat)k + 1 && f[1] == (GLfloat)k + 2 && f[2] == (GLfloat)k + 3 && f[3] == (GLfloat)k + 4,
               "unit %u: %f %f %f %f", k, f[0], f[1], f[2], f[3]);
    }
    CHECK(C->tc_qmask == 0xf);          /* each q is not 1 */
    /* GL_TEXTURE4 and up: refused, nothing changed */
    X(ActiveTextureARB)(GL_TEXTURE0_ARB + 4);
    CHECK(err() == GL_INVALID_ENUM && C->active_unit == 3);
    X(ClientActiveTextureARB)(GL_TEXTURE0_ARB + 4);
    CHECK(err() == GL_INVALID_ENUM && C->client_unit == 3);
    X(MultiTexCoord2fARB)(GL_TEXTURE0_ARB + 4, 9, 9);
    CHECK(err() == GL_INVALID_ENUM);
    for (k = 0; k < 4; k++) CHECK(C->tc[k][0] == (GLfloat)k + 1);
    /* the unit numbers (Quake III's r_primitives 3, imm.c) up to 3 */
    X(MultiTexCoord2fARB)(3, 5, 6);
    X(MultiTexCoord2fARB)(2, 7, 8);
    CHECK(err() == GL_NO_ERROR && C->tc[3][0] == 5 && C->tc[3][1] == 6 && C->tc[3][2] == 0 && C->tc[3][3] == 1 &&
          C->tc[2][0] == 7 && C->tc[2][3] == 1 && C->tc_qmask == 3);
    X(MultiTexCoord2fARB)(4, 1, 1);
    CHECK(err() == GL_INVALID_ENUM && C->tc[0][0] == 1);
    /* the crossbar's sources: GL_TEXTURE0 .. GL_TEXTURE3, GL_TEXTURE4 refused */
    active(2);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
    for (k = 0; k < 4; k++) {
        G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE1_RGB, (GLint)(GL_TEXTURE0 + k));
        G(GetTexEnviv)(GL_TEXTURE_ENV, GL_SOURCE1_RGB, &v);
        CHECK(err() == GL_NO_ERROR && v == (GLint)(GL_TEXTURE0 + k));
    }
    G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE1_ALPHA, (GLint)(GL_TEXTURE0 + 4));
    CHECK(err() == GL_INVALID_ENUM && C->comb[2].src_alpha[1] == GL_PREVIOUS);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE1_RGB, GL_PREVIOUS);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    units_off();
}

/* the shell's bound and the reported row */
static void bounds(void)
{
    static const u32 cases[4][2] = { { 2, 2 }, { 3, 3 }, { 9, 4 }, { 1, 4 } };  /* tex_units, the units */
    u32 i;
    GLint v;
    for (i = 0; i < 4; i++) {
        u32 n = cases[i][1];
        teardown();
        setup_units = cases[i][0];
        CHECK(setup(16, 16, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
        v = 0;
        G(GetIntegerv)(GL_MAX_TEXTURE_UNITS, &v);
        CHECKF(v == (GLint)n && gl_units() == n, "GlTexUnits %u: %d units", cases[i][0], v);
        active(n - 1);
        CHECK(err() == GL_NO_ERROR && C->active_unit == n - 1);
        X(ActiveTextureARB)(GL_TEXTURE0_ARB + n);
        CHECK(err() == GL_INVALID_ENUM && C->active_unit == n - 1);
        X(ClientActiveTextureARB)(GL_TEXTURE0_ARB + n);
        CHECK(err() == GL_INVALID_ENUM);
        X(MultiTexCoord2fARB)(GL_TEXTURE0_ARB + n, 1, 1);
        X(MultiTexCoord2fARB)(n, 1, 1);
        CHECK(err() == GL_INVALID_ENUM && C->tc[n < GL_TEX_UNITS ? n : 0][0] == 0);
        X(MultiTexCoord2fARB)(n - 1, 2, 2);
        CHECK(err() == GL_NO_ERROR && C->tc[n - 1][0] == 2);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE0_RGB, (GLint)(GL_TEXTURE0 + n));
        CHECK(err() == GL_INVALID_ENUM);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE0_RGB, (GLint)(GL_TEXTURE0 + n - 1));
        CHECK(err() == GL_NO_ERROR);
        /* the options changed under the context (the host tests do): the
         * reported row's count under the same bound (2 until V14), then the
         * pending row's again */
        gl_scr.options &= ~GL_OPT_EXT_TEST;
        {
            const struct gl_limit *l = gl_caps_limit(GL_MAX_TEXTURE_UNITS);
            u32 r = l ? (u32)l->v[0] : 0;
            if (r > n) r = n;
            G(GetIntegerv)(GL_MAX_TEXTURE_UNITS, &v);
            CHECKF(r >= 2 && v == (GLint)r && gl_units() == r, "reported under GlTexUnits %u: %d units", cases[i][0], v);
        }
        gl_scr.options |= GL_OPT_EXT_TEST;
        G(GetIntegerv)(GL_MAX_TEXTURE_UNITS, &v);
        CHECK(v == (GLint)n);
    }
    /* reported (no GL_OPT_EXT_TEST): the limit row's 2 until V14 (rule 1) */
    teardown();
    setup_units = 0;
    setup_opts = 0;
    CHECK(setup(16, 16, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    {
        const struct gl_limit *l = gl_caps_limit(GL_MAX_TEXTURE_UNITS);
        u32 n = l ? (u32)l->v[0] : 0;
        G(GetIntegerv)(GL_MAX_TEXTURE_UNITS, &v);
        CHECKF(err() == GL_NO_ERROR && n >= 2 && v == (GLint)n && gl_units() == n, "reported: %d units (row %u)", v, n);
        X(ActiveTextureARB)(GL_TEXTURE0_ARB + n);
        CHECK(n >= GL_TEX_UNITS || err() == GL_INVALID_ENUM);
        err();
    }
    teardown();
    setup_opts = GL_OPT_EXT_TEST;
    CHECK(setup(64, 48, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
}

/* ------------------------------------------------------------ units 2 and 3's state */

static void unit_state(void)
{
    static const GLenum modes[4] = { GL_MODULATE, GL_DECAL, GL_BLEND, GL_REPLACE };
    GLint v;
    GLfloat f[16];
    u32 u;
    for (u = 0; u < 4; u++) {
        GLfloat ec[4];
        active(u);
        G(BindTexture)(GL_TEXTURE_2D, 100 + u);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, (GLint)modes[u]);
        ec[0] = 0.25f * (GLfloat)u; ec[1] = 0.5f; ec[2] = 0.0f; ec[3] = 1.0f;
        G(TexEnvfv)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, ec);
        if (u & 1) G(Enable)(GL_TEXTURE_2D);
        G(MatrixMode)(GL_TEXTURE);
        G(LoadIdentity)();
        G(Translatef)((GLfloat)u, 0.0f, 0.0f);
        if (u == 3) G(PushMatrix)();
        G(MatrixMode)(GL_MODELVIEW);
        G(TexGeni)(GL_S, GL_TEXTURE_GEN_MODE, u == 2 ? GL_OBJECT_LINEAR : GL_EYE_LINEAR);
        if (u == 2) G(Enable)(GL_TEXTURE_GEN_S);
    }
    CHECK(err() == GL_NO_ERROR);
    for (u = 0; u < 4; u++) {
        active(u);
        G(GetIntegerv)(GL_TEXTURE_BINDING_2D, &v);
        CHECKF(v == (GLint)(100 + u), "unit %u binding %d", u, v);
        G(GetTexEnviv)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, &v);
        CHECK(v == (GLint)modes[u]);
        G(GetTexEnvfv)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, f);
        CHECK(f[0] == 0.25f * (GLfloat)u && f[1] == 0.5f);
        CHECK(G(IsEnabled)(GL_TEXTURE_2D) == ((u & 1) ? GL_TRUE : GL_FALSE) && gl_unit_on(C, u, GLC_TEXTURE_2D) == (int)(u & 1));
        CHECK(G(IsEnabled)(GL_TEXTURE_GEN_S) == (u == 2 ? GL_TRUE : GL_FALSE));
        G(GetFloatv)(GL_TEXTURE_MATRIX, f);
        CHECK(f[12] == (GLfloat)u);
        G(GetIntegerv)(GL_TEXTURE_STACK_DEPTH, &v);
        CHECK(v == (u == 3 ? 2 : 1));
        G(GetTexGeniv)(GL_S, GL_TEXTURE_GEN_MODE, &v);
        CHECK(v == (GLint)(u == 2 ? GL_OBJECT_LINEAR : GL_EYE_LINEAR));
        G(GetIntegerv)(GL_TEXTURE_BINDING_1D, &v);
        CHECK(v == 0 && err() == GL_NO_ERROR);
    }
    /* unit 3's stack: full at the limit's 2, popped back */
    active(3);
    G(MatrixMode)(GL_TEXTURE);
    G(PushMatrix)();
    CHECK(err() == GL_STACK_OVERFLOW && C->tex_n[3] == 2 && C->tex_n[2] == 1);
    G(PopMatrix)();
    G(PopMatrix)();
    CHECK(err() == GL_STACK_UNDERFLOW && C->tex_n[3] == 1);
    G(MatrixMode)(GL_MODELVIEW);
    active(0);
    for (u = 0; u < 4; u++) {
        active(u);
        G(TexGeni)(GL_S, GL_TEXTURE_GEN_MODE, GL_EYE_LINEAR);
        G(BindTexture)(GL_TEXTURE_2D, 0);
    }
    units_off();
}

/* ------------------------------------------------------------ four environments in the interpreter */

/* table 3.11 and GL_EXT_texture_env_add's on an RGBA texture: f the
 * incoming colour, t the texel, c the environment colour */
static void ref_env(GLenum mode, const double *f, const double *t, const double *c, double *o)
{
    u32 k;
    for (k = 0; k < 3; k++) {
        switch (mode) {
        case GL_REPLACE: o[k] = t[k]; break;
        case GL_MODULATE: o[k] = f[k] * t[k]; break;
        case GL_DECAL: o[k] = f[k] * (1 - t[3]) + t[k] * t[3]; break;
        case GL_BLEND: o[k] = f[k] * (1 - t[k]) + c[k] * t[k]; break;
        default: o[k] = f[k] + t[k]; break;
        }
    }
    o[3] = mode == GL_REPLACE ? t[3] : mode == GL_DECAL ? f[3] : f[3] * t[3];
    for (k = 0; k < 4; k++) o[k] = o[k] < 0 ? 0 : o[k] > 1 ? 1 : o[k];
}

static u32 rng = 7;
static u32 rnd8(void)
{
    rng = rng * 1103515245u + 12345u;
    return (rng >> 16) & 255u;
}

/* the generated pixel program of the context's units in the interpreter:
 * fragment colour frag, unit u's texel tex[u] (1 x 1), every coordinate
 * (0.5, 0.5); out the colour */
static int run_ps(const float *frag, float (*tex)[4], float *out, struct ffps_key *pk)
{
    struct ff_d3d_state s;
    struct ffvs_key vk;
    struct sh_ir_module mod;
    struct sh_interp_io io;
    struct sh_diag d;
    struct sh_texture tx[GL_TEX_UNITS];
    static GLfloat k[16][4];
    u32 i, u;
    s32 oc;
    gl_ffmap_state(C, &s);
    ff_build_keys(&s, &vk, pk, NULL);
    if (sh_build_ffps(pk, &mod, &d) != SH_OK) {
        CHECKF(0, "ffps: %s", d.msg);
        return 1;
    }
    gl_ffmap_ps_constants(C, k, 16);
    sh_interp_io_init(&io);
    io.fconst = (const float (*)[4])k;
    io.nfconst = 16;
    for (u = 0; u < GL_TEX_UNITS; u++) {
        memset(&tx[u], 0, sizeof tx[u]);
        tx[u].target = IR_TEX_2D;
        tx[u].width = tx[u].height = tx[u].depth = 1;
        tx[u].texels = tex[u];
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
        CHECKF(0, "interp: %s", d.msg);
        ir_module_fini(&mod);
        return 1;
    }
    memcpy(out, io.outputs[oc], 16);
    ir_module_fini(&mod);
    return 0;
}

static void four_env(void)
{
    static const GLenum modes[5] = { GL_MODULATE, GL_DECAL, GL_BLEND, GL_REPLACE, GL_ADD };
    u32 trial, runs = 0;
    for (trial = 0; trial < 400; trial++) {
        float frag[4], tex[GL_TEX_UNITS][4], out[4];
        double cur[4], t[4], cc[4], o[4];
        struct ffps_key pk;
        u32 u, k, last = 0, on = (trial % 15) + 1;      /* every set of units that are on */
        for (k = 0; k < 4; k++) frag[k] = (float)(rnd8() / 255.0);
        for (u = 0; u < GL_TEX_UNITS; u++) {
            C->unit_on[u] = (u8)((on >> u) & 1);
            C->unit_base[u] = GL_BASE_RGBA;
            C->env_mode[u] = modes[(trial / 15 + u * 3 + rnd8()) % 5];
            for (k = 0; k < 4; k++) {
                tex[u][k] = (float)(rnd8() / 255.0);
                C->env_color[u][k] = (float)(rnd8() / 255.0);
            }
            if (C->unit_on[u]) last = u + 1;
        }
        if (run_ps(frag, tex, out, &pk)) continue;
        for (k = 0; k < 4; k++) cur[k] = frag[k];
        for (u = 0; u < GL_TEX_UNITS; u++) {
            if (!C->unit_on[u]) continue;
            for (k = 0; k < 4; k++) {
                t[k] = tex[u][k];
                cc[k] = C->env_color[u][k];
            }
            ref_env(C->env_mode[u], cur, t, cc, o);
            memcpy(cur, o, sizeof cur);
        }
        for (k = 0; k < 4; k++)
            CHECKF(fabs(out[k] - cur[k]) < 1e-5, "units %x modes %x %x %x %x: component %u is %f, GL says %f", on,
                   C->env_mode[0], C->env_mode[1], C->env_mode[2], C->env_mode[3], k, out[k], cur[k]);
        CHECK(pk.nstages == last);
        for (u = 0; u < GL_TEX_UNITS; u++) CHECK((pk.st[u].tex != 0) == (C->unit_on[u] != 0));
        runs++;
    }
    printf("test_gl_tex4: %u four-unit environment programs run\n", runs);
    /* combine with the crossbar: unit 0 takes unit 3's texture (REPLACE),
     * unit 3 unit 0's times the previous result (MODULATE), units 1 and 2
     * off: the colour is T0 T3, alpha too */
    {
        float frag[4] = { 0.5f, 0.5f, 0.5f, 0.5f }, tex[GL_TEX_UNITS][4], out[4];
        struct ffps_key pk;
        u32 u, k;
        for (u = 0; u < GL_TEX_UNITS; u++)
            for (k = 0; k < 4; k++) tex[u][k] = (float)((u * 40 + k * 50 + 30) % 256) / 255.0f;
        active(0);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_REPLACE);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_REPLACE);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_TEXTURE3);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE0_ALPHA, GL_TEXTURE3);
        active(3);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_MODULATE);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_MODULATE);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_TEXTURE0);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE0_ALPHA, GL_TEXTURE0);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE1_RGB, GL_PREVIOUS);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE1_ALPHA, GL_PREVIOUS);
        active(0);
        CHECK(err() == GL_NO_ERROR);
        for (u = 0; u < GL_TEX_UNITS; u++) C->unit_on[u] = (u8)(u == 0 || u == 3);
        if (!run_ps(frag, tex, out, &pk))
            for (k = 0; k < 4; k++)
                CHECKF(fabs(out[k] - (double)tex[0][k] * tex[3][k]) < 1e-5, "crossbar: component %u is %f, T0 T3 %f", k,
                       out[k], (double)tex[0][k] * tex[3][k]);
        CHECK(pk.nstages == 4 && pk.st[0].tex && pk.st[3].tex && !pk.st[1].tex && !pk.st[2].tex);
        for (u = 0; u < GL_TEX_UNITS; u++) C->unit_on[u] = 0;
        active(3);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_TEXTURE);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE0_ALPHA, GL_TEXTURE);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE1_RGB, GL_PREVIOUS);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE1_ALPHA, GL_PREVIOUS);
        active(0);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_TEXTURE);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE0_ALPHA, GL_TEXTURE);
    }
    units_off();
}

/* ------------------------------------------------------------ the draws */

static const u8 col4[4][4] = { { 255, 0, 0, 255 }, { 0, 255, 0, 255 }, { 0, 0, 255, 255 }, { 128, 128, 128, 255 } };

/* the TIC entry bound for sampler u of the pixel stage in the log */
static u32 tic_of_unit(u32 u)
{
    u32 i, t = ~0u;
    for (i = 0; i < fake_count(&F, S3, NV50_3D_BIND_TIC(2)); i++) {
        u32 v = fake_nth(&F, S3, NV50_3D_BIND_TIC(2), i);
        if (((v >> 1) & 0x7f) == u) t = v >> 9;
    }
    return t;
}

static u32 tsc_binds_of_unit(u32 u)
{
    u32 i, n = 0;
    for (i = 0; i < fake_count(&F, S3, NV50_3D_BIND_TSC(2)); i++)
        if (((fake_nth(&F, S3, NV50_3D_BIND_TSC(2), i) >> 4) & 0xff) == u) n++;
    return n;
}

static void draws(void)
{
    static GLfloat v[8] = { 0, 0, 1, 0, 1, 1, 0, 1 }, t2[8], t3[12];
    static const GLubyte idx[4] = { 3, 2, 1, 0 };
    s32 tc[GL_TEX_UNITS];
    u32 u, k, i;
    for (u = 0; u < GL_TEX_UNITS; u++) tex_on(u, 110 + u, col4[u], 1);
    /* immediate mode on four units: the wide4 layout, 104 bytes a vertex */
    fake_log_reset(&F);
    CHECK((gl_ffmap_needs(C) & GL_NEED_UNITS4) && gl_wide_layout(C) == GL_LAYOUT_WIDE4);
    G(Begin)(GL_TRIANGLES);
    for (k = 0; k < 3; k++) {
        for (u = 0; u < GL_TEX_UNITS; u++)
            X(MultiTexCoord2fARB)(GL_TEXTURE0_ARB + u, (GLfloat)(10 * u + k), (GLfloat)(20 * u + k) * 0.5f);
        G(Vertex2f)((GLfloat)k, 0.0f);
    }
    CHECK(C->imm_wide == GL_LAYOUT_WIDE4);
    G(End)();
    G(Flush)();
    CHECK(err() == GL_NO_ERROR && F.draw.n == 3 && !F.draw.oob && !F.draw.off && !F.draw.badfmt);
    for (u = 0; u < GL_TEX_UNITS; u++) {
        tc[u] = hw_of(IR_SEM_TEXCOORD, u);
        CHECKF(C->unit_on[u] && tc[u] >= 0 && tic_of_unit(u) == (u32)C->bound[u]->tic && tsc_binds_of_unit(u) >= 1,
               "unit %u: on %u, input %d, TIC %u (bound %d)", u, C->unit_on[u], tc[u], tic_of_unit(u), C->bound[u]->tic);
    }
    CHECK(tic_of_unit(0) != tic_of_unit(2) && tic_of_unit(1) != tic_of_unit(3) && tic_of_unit(2) != tic_of_unit(3));
    for (k = 0; k < 3; k++)
        for (u = 0; u < GL_TEX_UNITS; u++)
            if (tc[u] >= 0)
                CHECKF(near4(F.draw.attr[k][tc[u]], 10.0 * u + k, (20.0 * u + k) * 0.5, 0, 1), "vertex %u unit %u: %f %f",
                       k, u, F.draw.attr[k][tc[u]][0], F.draw.attr[k][tc[u]][1]);
    CHECK(stride_of(hw_of(IR_SEM_POSITION, 0)) == 104 && stride_of(tc[3]) == 104 && gl_scr.fp->info.ninput >= 5);
    /* units 2 and 3 off: the compact layout of units 0 and 1 again */
    active(2);
    G(Disable)(GL_TEXTURE_2D);
    active(3);
    G(Disable)(GL_TEXTURE_2D);
    active(0);
    CHECK(!(gl_ffmap_needs(C) & GL_NEED_UNITS4) && gl_wide_layout(C) == GL_LAYOUT_WIDE);
    G(Begin)(GL_TRIANGLES);
    for (k = 0; k < 3; k++) {
        for (u = 0; u < GL_TEX_UNITS; u++)
            X(MultiTexCoord2fARB)(GL_TEXTURE0_ARB + u, (GLfloat)(10 * u + k), 1.0f);
        G(Vertex2f)((GLfloat)k, 0.0f);
    }
    CHECK(C->imm_wide == GL_LAYOUT_COMPACT);
    G(End)();
    G(Flush)();
    CHECK(err() == GL_NO_ERROR && F.draw.n == 3 && hw_of(IR_SEM_TEXCOORD, 2) < 0 && hw_of(IR_SEM_TEXCOORD, 3) < 0);
    tc[1] = hw_of(IR_SEM_TEXCOORD, 1);
    CHECK(tc[1] >= 0 && stride_of(tc[1]) == GL_VTX_BYTES && near4(F.draw.attr[2][tc[1]], 12, 1, 0, 1));
    /* a q other than 1 on unit 2, which is off: the compact layout stays;
     * on unit 1: the wide one (72 bytes) */
    X(MultiTexCoord4fARB)((GL_TEXTURE0_ARB + 2), 1, 1, 0, 2);
    G(Begin)(GL_POINTS);
    CHECK(C->imm_wide == GL_LAYOUT_COMPACT);
    G(Vertex2f)(0, 0);
    X(MultiTexCoord4fARB)(GL_TEXTURE1_ARB, 0.5f, 0.25f, 0.0f, 2.0f);
    G(Vertex2f)(1, 0);                  /* widened here: vertex 0 rewritten with unit 2's current coordinates */
    CHECK(C->imm_wide == GL_LAYOUT_WIDE && C->nv == 2);
    {
        const struct gl_vtxw *w = (const struct gl_vtxw *)C->vbuf;
        CHECK(w[0].tc[2][0] == 1 && w[0].tc[2][3] == 2 && w[0].tc[1][3] == 1 && w[1].tc[1][3] == 2 && w[1].tc[2][3] == 2);
    }
    G(End)();
    G(Flush)();
    tc[1] = hw_of(IR_SEM_TEXCOORD, 1);
    CHECK(err() == GL_NO_ERROR && F.draw.n == 2 && tc[1] >= 0 && stride_of(tc[1]) == 72 &&
          near4(F.draw.attr[1][tc[1]], 0.5, 0.25, 0, 2) && near4(F.draw.attr[0][tc[1]], 12, 1, 0, 1));
    X(MultiTexCoord4fARB)(GL_TEXTURE1_ARB, 0, 0, 0, 1);
    X(MultiTexCoord4fARB)((GL_TEXTURE0_ARB + 2), 0, 0, 0, 1);
    /* lighting with units 0 and 1: the wide layout; with unit 3 too: the wide4 one */
    G(Enable)(GL_LIGHTING);
    G(Enable)(GL_LIGHT0);
    G(Begin)(GL_POINTS);
    CHECK(C->imm_wide == GL_LAYOUT_WIDE);
    G(Vertex2f)(0, 0);
    G(End)();
    active(3);
    G(Enable)(GL_TEXTURE_2D);
    active(0);
    G(Begin)(GL_POINTS);
    CHECK(C->imm_wide == GL_LAYOUT_WIDE4);
    X(MultiTexCoord4fARB)((GL_TEXTURE0_ARB + 3), 0.25f, 0.5f, 0.75f, 2.0f);   /* projected: q 2 */
    G(Normal3f)(0, 0, 1);
    G(Vertex2f)(0, 0);
    G(End)();
    G(Flush)();
    tc[3] = hw_of(IR_SEM_TEXCOORD, 3);
    CHECK(err() == GL_NO_ERROR && tc[3] >= 0 && stride_of(tc[3]) == 104 && near4(F.draw.attr[0][tc[3]], 0.25, 0.5, 0.75, 2) &&
          C->src_q == 8 && ((const struct ffvs_key *)gl_scr.vp->key)->tc_proj[3]);
    G(Disable)(GL_LIGHTING);
    G(Disable)(GL_LIGHT0);
    X(MultiTexCoord4fARB)((GL_TEXTURE0_ARB + 3), 0, 0, 0, 1);
    /* arrays: units 2 and 3 from their own (ClientActiveTexture), 2 and 3
     * components; unit 3's array off: its current coordinates */
    active(2);
    G(Enable)(GL_TEXTURE_2D);
    active(0);
    for (i = 0; i < 4; i++) {
        t2[2 * i] = (GLfloat)i * 0.5f;
        t2[2 * i + 1] = 1.0f - (GLfloat)i;
        t3[3 * i] = (GLfloat)i;
        t3[3 * i + 1] = (GLfloat)i * 2.0f;
        t3[3 * i + 2] = 0.125f * (GLfloat)i;
    }
    G(VertexPointer)(2, GL_FLOAT, 0, v);
    G(EnableClientState)(GL_VERTEX_ARRAY);
    X(ClientActiveTextureARB)((GL_TEXTURE0_ARB + 2));
    G(TexCoordPointer)(2, GL_FLOAT, 0, t2);
    G(EnableClientState)(GL_TEXTURE_COORD_ARRAY);
    X(ClientActiveTextureARB)((GL_TEXTURE0_ARB + 3));
    G(TexCoordPointer)(3, GL_FLOAT, 0, t3);
    G(EnableClientState)(GL_TEXTURE_COORD_ARRAY);
    CHECK(C->arr[GL_ARR_TEX0 + 3].on && C->arr[GL_ARR_TEX0 + 3].size == 3 && C->arr[GL_ARR_TEX0 + 2].on &&
          !C->arr[GL_ARR_TEX0 + 1].on);
    X(ClientActiveTextureARB)(GL_TEXTURE0_ARB);
    G(DrawArrays)(GL_QUADS, 0, 4);
    G(Flush)();
    tc[2] = hw_of(IR_SEM_TEXCOORD, 2);
    tc[3] = hw_of(IR_SEM_TEXCOORD, 3);
    CHECK(err() == GL_NO_ERROR && F.draw.n == 4 && tc[2] >= 0 && tc[3] >= 0 && !F.draw.oob);
    for (i = 0; i < 4; i++)
        CHECKF(near4(F.draw.attr[i][tc[2]], t2[2 * i], t2[2 * i + 1], 0, 1) &&
               near4(F.draw.attr[i][tc[3]], t3[3 * i], t3[3 * i + 1], t3[3 * i + 2], 1),
               "array vertex %u: unit 2 %f %f, unit 3 %f %f %f", i, F.draw.attr[i][tc[2]][0], F.draw.attr[i][tc[2]][1],
               F.draw.attr[i][tc[3]][0], F.draw.attr[i][tc[3]][1], F.draw.attr[i][tc[3]][2]);
    G(DrawElements)(GL_QUADS, 4, GL_UNSIGNED_BYTE, idx);
    G(Flush)();
    for (i = 0; i < 4; i++) CHECK(near4(F.draw.attr[i][tc[3]], t3[3 * (3 - i)], t3[3 * (3 - i) + 1], t3[3 * (3 - i) + 2], 1));
    /* glArrayElement inside glBegin/glEnd: the wide4 layout from the arrays */
    G(Begin)(GL_QUADS);
    for (i = 0; i < 4; i++) G(ArrayElement)((GLint)i);
    CHECK(C->imm_wide == GL_LAYOUT_WIDE4);
    G(End)();
    G(Flush)();
    tc[3] = hw_of(IR_SEM_TEXCOORD, 3);
    CHECK(err() == GL_NO_ERROR && F.draw.n == 4 && stride_of(tc[3]) == 104 &&
          near4(F.draw.attr[2][tc[3]], t3[6], t3[7], t3[8], 1) && near4(F.draw.attr[1][hw_of(IR_SEM_TEXCOORD, 2)], t2[2], t2[3], 0, 1));
    X(ClientActiveTextureARB)((GL_TEXTURE0_ARB + 3));
    G(DisableClientState)(GL_TEXTURE_COORD_ARRAY);
    X(ClientActiveTextureARB)(GL_TEXTURE0_ARB);
    X(MultiTexCoord4fARB)((GL_TEXTURE0_ARB + 3), 0.75f, 0.5f, 0.25f, 1.0f);
    G(DrawArrays)(GL_QUADS, 0, 4);
    G(Flush)();
    tc[3] = hw_of(IR_SEM_TEXCOORD, 3);
    for (i = 0; i < 4; i++) CHECK(near4(F.draw.attr[i][tc[3]], 0.75, 0.5, 0.25, 1));
    G(DisableClientState)(GL_VERTEX_ARRAY);
    units_off();
    /* the wide4 layout's most vertices a primitive: one ring segment */
    tex_on(3, 113, col4[3], 1);
    {
        u32 lines0;
        G(Begin)(GL_POINTS);            /* the programs made first: their log lines before lines0 */
        G(Vertex2f)(0.0f, 0.0f);
        G(End)();
        G(Flush)();
        C->logged &= ~GL_LOG_BIG;
        lines0 = F.lines;
        fake_log_reset(&F);
        G(Begin)(GL_POINTS);
        for (k = 0; k < GL_VTXW4_MAX + 7; k++) G(Vertex2f)((GLfloat)(k & 63), 1.0f);
        G(End)();
        G(Flush)();
        CHECKF(err() == GL_NO_ERROR && fake_nth(&F, S3, NV50_3D_VERTEX_BUFFER_COUNT, 0) == GL_VTXW4_MAX &&
               F.draw.n == GL_VTXW4_MAX && !F.draw.oob && F.lines == lines0 + 1,
               "a wide4 primitive of %u vertices: %u drawn (most %u)", GL_VTXW4_MAX + 7,
               fake_nth(&F, S3, NV50_3D_VERTEX_BUFFER_COUNT, 0), GL_VTXW4_MAX);
    }
    units_off();
    for (u = 0; u < GL_TEX_UNITS; u++) {
        GLuint t = 110 + u;
        G(DeleteTextures)(1, &t);
    }
    CHECK(err() == GL_NO_ERROR);
}

/* ------------------------------------------------------------ attribute stacks, lists, the raster position */

static void attrib4(void)
{
    GLint v;
    GLfloat ec[4] = { 0.25f, 0.5f, 0.75f, 1.0f };
    active(3);
    G(BindTexture)(GL_TEXTURE_2D, 130);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_BLEND);
    G(TexEnvfv)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, ec);
    G(Enable)(GL_TEXTURE_2D);
    G(TexGeni)(GL_S, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    G(Enable)(GL_TEXTURE_GEN_S);
    X(MultiTexCoord4fARB)((GL_TEXTURE0_ARB + 2), 1, 2, 3, 4);
    G(PushAttrib)(GL_TEXTURE_BIT | GL_ENABLE_BIT | GL_CURRENT_BIT);
    G(BindTexture)(GL_TEXTURE_2D, 131);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    ec[0] = 0;
    G(TexEnvfv)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, ec);
    G(Disable)(GL_TEXTURE_2D);
    G(TexGeni)(GL_S, GL_TEXTURE_GEN_MODE, GL_EYE_LINEAR);
    G(Disable)(GL_TEXTURE_GEN_S);
    active(1);
    X(MultiTexCoord4fARB)((GL_TEXTURE0_ARB + 2), 9, 9, 9, 1);
    G(PopAttrib)();
    CHECK(err() == GL_NO_ERROR && C->active_unit == 3 && C->bound[3]->name == 130 && C->env_mode[3] == GL_BLEND &&
          C->env_color[3][0] == 0.25f && gl_unit_on(C, 3, GLC_TEXTURE_2D) && gl_unit_on(C, 3, GLC_TEXTURE_GEN_S) &&
          C->st.gen_mode[3][0] == GL_OBJECT_LINEAR && C->tc[2][0] == 1 && C->tc[2][3] == 4 && (C->tc_qmask & 4));
    /* each group alone: GL_ENABLE_BIT keeps unit 3's binding as it is now */
    G(PushAttrib)(GL_ENABLE_BIT);
    G(Disable)(GL_TEXTURE_2D);
    G(BindTexture)(GL_TEXTURE_2D, 132);
    G(PopAttrib)();
    CHECK(gl_unit_on(C, 3, GLC_TEXTURE_2D) && C->bound[3]->name == 132);
    /* the client state: unit 3's array and the client unit */
    X(ClientActiveTextureARB)((GL_TEXTURE0_ARB + 3));
    G(PushClientAttrib)(GL_CLIENT_VERTEX_ARRAY_BIT);
    G(TexCoordPointer)(2, GL_SHORT, 0, ec);
    G(EnableClientState)(GL_TEXTURE_COORD_ARRAY);
    X(ClientActiveTextureARB)((GL_TEXTURE0_ARB + 2));
    G(PopClientAttrib)();
    CHECK(err() == GL_NO_ERROR && C->client_unit == 3 && !C->arr[GL_ARR_TEX0 + 3].on && C->arr[GL_ARR_TEX0 + 3].type == GL_FLOAT);
    G(GetIntegerv)(GL_CLIENT_ACTIVE_TEXTURE, &v);
    CHECK(v == GL_TEXTURE3);
    X(ClientActiveTextureARB)(GL_TEXTURE0_ARB);
    G(BindTexture)(GL_TEXTURE_2D, 0);
    G(TexGeni)(GL_S, GL_TEXTURE_GEN_MODE, GL_EYE_LINEAR);
    units_off();
}

static void lists4(void)
{
    G(NewList)(41, GL_COMPILE);
    X(ActiveTextureARB)((GL_TEXTURE0_ARB + 3));
    G(BindTexture)(GL_TEXTURE_2D, 140);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_ADD);
    G(Enable)(GL_TEXTURE_2D);
    X(MultiTexCoord2fARB)((GL_TEXTURE0_ARB + 2), 0.5f, 0.25f);
    X(ActiveTextureARB)(GL_TEXTURE0_ARB + 4);   /* an error when the list runs */
    G(EndList)();
    CHECK(err() == GL_NO_ERROR && C->active_unit == 0 && C->tc[2][0] == 0 && !gl_unit_on(C, 3, GLC_TEXTURE_2D));
    G(CallList)(41);
    CHECK(err() == GL_INVALID_ENUM && C->active_unit == 3 && C->bound[3]->name == 140 && C->env_mode[3] == GL_ADD &&
          gl_unit_on(C, 3, GLC_TEXTURE_2D) && C->tc[2][0] == 0.5f && C->tc[2][1] == 0.25f && C->tc[2][3] == 1.0f);
    G(DeleteLists)(41, 1);
    G(BindTexture)(GL_TEXTURE_2D, 0);
    units_off();
}

/* GL_CURRENT_RASTER_TEXTURE_COORDS of the active unit: unit 3's through
 * its texture matrix, unit 2's generated (2.12, 2.10.4) */
static void rpos4(void)
{
    GLfloat f[4];
    static const GLfloat plane[4] = { 2, 0, 0, 0.5f };
    active(3);
    G(MatrixMode)(GL_TEXTURE);
    G(Translatef)(0.5f, 0.0f, 0.0f);
    G(MatrixMode)(GL_MODELVIEW);
    X(MultiTexCoord4fARB)((GL_TEXTURE0_ARB + 3), 1, 2, 3, 1);
    active(2);
    G(TexGeni)(GL_S, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    G(TexGenfv)(GL_S, GL_OBJECT_PLANE, plane);
    G(Enable)(GL_TEXTURE_GEN_S);
    X(MultiTexCoord4fARB)((GL_TEXTURE0_ARB + 2), 7, 8, 9, 1);
    G(RasterPos2f)(0.25f, 0.0f);
    G(GetFloatv)(GL_CURRENT_RASTER_TEXTURE_COORDS, f);
    CHECKF(err() == GL_NO_ERROR && near4(f, 1.0, 8, 9, 1), "unit 2: %f %f %f %f", f[0], f[1], f[2], f[3]);
    active(3);
    G(GetFloatv)(GL_CURRENT_RASTER_TEXTURE_COORDS, f);
    CHECKF(near4(f, 1.5, 2, 3, 1), "unit 3: %f %f %f %f", f[0], f[1], f[2], f[3]);
    active(1);
    G(GetFloatv)(GL_CURRENT_RASTER_TEXTURE_COORDS, f);
    CHECK(near4(f, 0, 0, 0, 1));
    active(2);
    G(Disable)(GL_TEXTURE_GEN_S);
    G(TexGeni)(GL_S, GL_TEXTURE_GEN_MODE, GL_EYE_LINEAR);
    units_off();
}

int main(void)
{
    setup_opts = GL_OPT_EXT_TEST;       /* the pending row of GL_MAX_TEXTURE_UNITS (caps.c) */
    CHECK(setup(64, 48, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    units();
    bounds();
    unit_state();
    four_env();
    draws();
    attrib4();
    lists4();
    rpos4();
    CHECK(F.bad_headers == 0);
    teardown();
    return done("test_gl_tex4");
}
