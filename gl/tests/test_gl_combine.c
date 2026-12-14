/* SPDX-License-Identifier: MIT */
/* test_gl_combine.c - the combine texture environment and the LOD bias on
 * the host (G18):
 *   - GL_EXT_texture_env_combine / GL_ARB_texture_env_combine and
 *     GL_NV_texture_env_combine4: each unit's state, its initial values,
 *     glTexEnv and glGetTexEnv of every parameter, the errors, and
 *     everything refused while no extension is reported;
 *   - the mapping (tex.c gl_tex_combine_stage): which stage operation
 *     each function takes at each scale, i.e. where Direct3D has the form
 *     and where the generators' OpenGL fields carry it;
 *   - the result: functions, sources, operands and scales on two units
 *     over the six base formats, through ffmap.c, the key builder and the
 *     generated pixel program in the interpreter with a texel on each
 *     sampler, against a reference written from the extensions' text
 *     (ARB_texture_env_combine's table of functions and its "Arg" rules,
 *     NV_texture_env_combine4's ADD and ADD_SIGNED), independent of gl/;
 *   - GL 1.3's dot3 functions (GL_ARB_texture_env_dot3's row): GL_DOT3_RGB
 *     and GL_DOT3_RGBA as GL_COMBINE_RGB's functions only, refused while
 *     neither is in force; their stage operations (FF_TOP_GL_DOT3RGB,
 *     DOTPRODUCT3 with the alpha at GL_ALPHA_SCALE); among the random
 *     environments against 1.3's table 3.24 in doubles;
 *   - GL 1.4's crossbar (3.8.13, GL_ARB_texture_env_crossbar's row):
 *     GL_TEXTUREn as GL_COMBINE's sources, mapped as combine4's (the
 *     generators' FF_TA_GL_TEX0 + n, the unit read sampling for it), among
 *     the random environments; a unit that is off read as (0, 0, 0, 1)
 *     (docs/history/plans/gl14-plan.md D14; 1.4 leaves it undefined);
 *   - GL_EXT_texture_lod_bias: each unit's bias, its queries, and the
 *     bias field of the TSC entry a draw binds for the unit. */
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

static GLint geti(GLenum pname)
{
    GLint v = -1;
    G(GetTexEnviv)(GL_TEXTURE_ENV, pname, &v);
    return v;
}

/* ------------------------------------------------------------ state */

static void state(void)
{
    static const GLenum funcs[6] = { GL_REPLACE, GL_MODULATE, GL_ADD, GL_ADD_SIGNED, GL_INTERPOLATE, GL_SUBTRACT };
    static const GLenum srcs[7] = { GL_TEXTURE, GL_CONSTANT, GL_PRIMARY_COLOR, GL_PREVIOUS, GL_ZERO, GL_TEXTURE0_ARB,
                                    GL_TEXTURE1_ARB };
    static const GLenum ops[4] = { GL_SRC_COLOR, GL_ONE_MINUS_SRC_COLOR, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA };
    GLfloat f[4];
    GLint iv[4];
    u32 i, k, u;
    /* the initial state of both units (ARB_texture_env_combine's additions
     * to table 6.17; combine4's fourth source and operand) */
    for (u = 0; u < 2; u++) {
        X(ActiveTextureARB)(GL_TEXTURE0_ARB + u);
        CHECK(geti(GL_TEXTURE_ENV_MODE) == GL_MODULATE);
        CHECK(geti(GL_COMBINE_RGB) == GL_MODULATE && geti(GL_COMBINE_ALPHA) == GL_MODULATE);
        CHECK(geti(GL_SOURCE0_RGB) == GL_TEXTURE && geti(GL_SOURCE1_RGB) == GL_PREVIOUS && geti(GL_SOURCE2_RGB) == GL_CONSTANT);
        CHECK(geti(GL_SOURCE0_ALPHA) == GL_TEXTURE && geti(GL_SOURCE1_ALPHA) == GL_PREVIOUS &&
              geti(GL_SOURCE2_ALPHA) == GL_CONSTANT);
        CHECK(geti(GL_OPERAND0_RGB) == GL_SRC_COLOR && geti(GL_OPERAND1_RGB) == GL_SRC_COLOR &&
              geti(GL_OPERAND2_RGB) == GL_SRC_ALPHA);
        CHECK(geti(GL_OPERAND0_ALPHA) == GL_SRC_ALPHA && geti(GL_OPERAND1_ALPHA) == GL_SRC_ALPHA &&
              geti(GL_OPERAND2_ALPHA) == GL_SRC_ALPHA);
        CHECK(geti(GL_SOURCE3_RGB_NV) == GL_ZERO && geti(GL_SOURCE3_ALPHA_NV) == GL_ZERO &&
              geti(GL_OPERAND3_RGB_NV) == GL_ONE_MINUS_SRC_COLOR && geti(GL_OPERAND3_ALPHA_NV) == GL_ONE_MINUS_SRC_ALPHA);
        CHECK(geti(GL_RGB_SCALE) == 1 && geti(GL_ALPHA_SCALE) == 1);
        G(GetTexEnvfv)(GL_TEXTURE_ENV, GL_RGB_SCALE, f);
        CHECK(f[0] == 1.0f && err() == GL_NO_ERROR);
    }
    /* every value of every parameter, on unit 1; unit 0 keeps its own */
    for (i = 0; i < 6; i++) {
        G(TexEnvi)(GL_TEXTURE_ENV, GL_COMBINE_RGB, (GLint)funcs[i]);
        G(TexEnvf)(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, (GLfloat)funcs[5 - i]);
        CHECK(err() == GL_NO_ERROR && geti(GL_COMBINE_RGB) == (GLint)funcs[i] && geti(GL_COMBINE_ALPHA) == (GLint)funcs[5 - i]);
    }
    /* GL 1.3's dot3 (GL_ARB_texture_env_dot3, pending under
     * GL_OPT_EXT_TEST): GL_COMBINE_RGB's functions; as GL_COMBINE_ALPHA's
     * GL_INVALID_ENUM (table 3.24), the state kept */
    G(TexEnvi)(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_DOT3_RGB);
    CHECK(err() == GL_NO_ERROR && geti(GL_COMBINE_RGB) == GL_DOT3_RGB && C->comb[1].rgb == GL_DOT3_RGB);
    G(TexEnvf)(GL_TEXTURE_ENV, GL_COMBINE_RGB, (GLfloat)GL_DOT3_RGBA);
    CHECK(err() == GL_NO_ERROR && geti(GL_COMBINE_RGB) == GL_DOT3_RGBA && C->comb[0].rgb == GL_MODULATE);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_DOT3_RGB); CHECK(err() == GL_INVALID_ENUM);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_DOT3_RGBA); CHECK(err() == GL_INVALID_ENUM);
    CHECK(geti(GL_COMBINE_ALPHA) == (GLint)funcs[0]);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_COMBINE_RGB, (GLint)funcs[5]);
    CHECK(err() == GL_NO_ERROR);
    for (k = 0; k < 4; k++)
        for (i = 0; i < 7; i++) {
            G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE0_RGB + k, (GLint)srcs[i]);
            G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE0_ALPHA + k, (GLint)srcs[6 - i]);
            CHECK(err() == GL_NO_ERROR && geti(GL_SOURCE0_RGB + k) == (GLint)srcs[i] &&
                  geti(GL_SOURCE0_ALPHA + k) == (GLint)srcs[6 - i]);
            CHECK(C->comb[1].src_rgb[k] == srcs[i] && C->comb[1].src_alpha[k] == srcs[6 - i] &&
                  C->comb[0].src_rgb[k] == (k == 0 ? GL_TEXTURE : k == 1 ? GL_PREVIOUS : k == 2 ? GL_CONSTANT : GL_ZERO));
        }
    for (k = 0; k < 4; k++)
        for (i = 0; i < 4; i++) {
            G(TexEnvi)(GL_TEXTURE_ENV, GL_OPERAND0_RGB + k, (GLint)ops[i]);
            G(TexEnvi)(GL_TEXTURE_ENV, GL_OPERAND0_ALPHA + k, (GLint)ops[2 + (i & 1)]);
            CHECK(err() == GL_NO_ERROR && geti(GL_OPERAND0_RGB + k) == (GLint)ops[i] &&
                  geti(GL_OPERAND0_ALPHA + k) == (GLint)ops[2 + (i & 1)]);
        }
    for (i = 0; i < 3; i++) {
        G(TexEnvf)(GL_TEXTURE_ENV, GL_RGB_SCALE, (GLfloat)(1 << i));
        G(TexEnvi)(GL_TEXTURE_ENV, GL_ALPHA_SCALE, 4 >> i);
        CHECK(err() == GL_NO_ERROR && geti(GL_RGB_SCALE) == 1 << i && geti(GL_ALPHA_SCALE) == 4 >> i &&
              C->comb[1].rgb_shift == i && C->comb[1].alpha_shift == 2 - i && C->comb[0].rgb_shift == 0);
    }
    f[0] = 2.0f;
    G(TexEnvfv)(GL_TEXTURE_ENV, GL_RGB_SCALE, f);
    iv[0] = 2;
    G(TexEnviv)(GL_TEXTURE_ENV, GL_ALPHA_SCALE, iv);
    G(GetTexEnvfv)(GL_TEXTURE_ENV, GL_ALPHA_SCALE, f);
    CHECK(err() == GL_NO_ERROR && geti(GL_RGB_SCALE) == 2 && f[0] == 2.0f);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
    CHECK(err() == GL_NO_ERROR && geti(GL_TEXTURE_ENV_MODE) == GL_COMBINE && C->env_mode[0] == GL_MODULATE);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE4_NV);
    CHECK(err() == GL_NO_ERROR && geti(GL_TEXTURE_ENV_MODE) == GL_COMBINE4_NV);
    /* the environment colour through glGetTexEnv (GL 1.1) */
    f[0] = 0.25f; f[1] = 0.5f; f[2] = 2.0f; f[3] = -1.0f;
    G(TexEnvfv)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, f);
    G(GetTexEnvfv)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, f);
    CHECK(f[0] == 0.25f && f[1] == 0.5f && f[2] == 1.0f && f[3] == 0.0f);
    G(GetTexEnviv)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, iv);
    CHECK(iv[2] == 2147483647 && iv[3] == 0 && iv[1] > 1073741000 && iv[1] < 1073742000 && err() == GL_NO_ERROR);
    /* errors: a value that is none of the parameter's (GL_INVALID_ENUM), a
     * scale that is not 1, 2 or 4 (GL_INVALID_VALUE); the state stays */
    G(TexEnvi)(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_DECAL); CHECK(err() == GL_INVALID_ENUM);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_BLEND); CHECK(err() == GL_INVALID_ENUM);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_TEXTURE_2D); CHECK(err() == GL_INVALID_ENUM);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE1_ALPHA, GL_TEXTURE0_ARB + GL_TEX_UNITS); CHECK(err() == GL_INVALID_ENUM);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_OPERAND0_RGB, GL_DST_COLOR); CHECK(err() == GL_INVALID_ENUM);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_OPERAND0_ALPHA, GL_SRC_COLOR); CHECK(err() == GL_INVALID_ENUM);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_OPERAND2_ALPHA, GL_ONE_MINUS_SRC_COLOR); CHECK(err() == GL_INVALID_ENUM);
    G(TexEnvf)(GL_TEXTURE_ENV, GL_RGB_SCALE, 3.0f); CHECK(err() == GL_INVALID_VALUE);
    G(TexEnvf)(GL_TEXTURE_ENV, GL_ALPHA_SCALE, 0.0f); CHECK(err() == GL_INVALID_VALUE);
    G(TexEnvf)(GL_TEXTURE_ENV, GL_RGB_SCALE, 8.0f); CHECK(err() == GL_INVALID_VALUE);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE0_RGB + 4, GL_TEXTURE); CHECK(err() == GL_INVALID_ENUM);
    G(TexEnvi)(GL_TEXTURE_2D, GL_COMBINE_RGB, GL_ADD); CHECK(err() == GL_INVALID_ENUM);
    G(GetTexEnviv)(GL_TEXTURE_ENV, GL_SOURCE0_RGB + 4, iv); CHECK(err() == GL_INVALID_ENUM);
    G(GetTexEnviv)(GL_TEXTURE_2D, GL_TEXTURE_ENV_MODE, iv); CHECK(err() == GL_INVALID_ENUM);
    CHECK(geti(GL_RGB_SCALE) == 2 && geti(GL_ALPHA_SCALE) == 2 && geti(GL_COMBINE_RGB) == GL_SUBTRACT);
    G(Begin)(GL_POINTS);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_ADD);
    G(GetTexEnviv)(GL_TEXTURE_ENV, GL_COMBINE_RGB, iv);
    G(End)();
    CHECK(err() == GL_INVALID_OPERATION && geti(GL_COMBINE_RGB) == GL_SUBTRACT);
    /* a change marks the programs dirty, the same value does not */
    C->dirty = 0;
    G(TexEnvi)(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_SUBTRACT);
    G(TexEnvf)(GL_TEXTURE_ENV, GL_RGB_SCALE, 2.0f);
    CHECK(C->dirty == 0);
    G(TexEnvf)(GL_TEXTURE_ENV, GL_RGB_SCALE, 4.0f);
    CHECK(C->dirty == GL_D_PROG);
    C->dirty = 0;
    G(TexEnvi)(GL_TEXTURE_ENV, GL_OPERAND1_RGB, GL_SRC_COLOR);
    CHECK(C->dirty == GL_D_PROG);
    X(ActiveTextureARB)(GL_TEXTURE0_ARB);
    CHECK(err() == GL_NO_ERROR);
}

/* nothing of it while no row of caps.c reports it (rule 1): this context
 * runs without GL_OPT_EXT_TEST, as the guest does before the rows are in */
static void unreported(void)
{
    GLint v = 7;
    GLfloat f = 7.0f;
    const char *x = (const char *)G(GetString)(GL_EXTENSIONS);
    /* GL 1.3's dot3 while neither GL 1.3 nor GL_ARB_texture_env_dot3 is reported */
    if (!gl_has_dot3() && strstr(x, "GL_ARB_texture_env_combine")) {
        G(TexEnvi)(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_DOT3_RGB); CHECK(err() == GL_INVALID_ENUM);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_DOT3_RGBA); CHECK(err() == GL_INVALID_ENUM);
        CHECK(C->comb[0].rgb == GL_MODULATE);
    }
    if (strstr(x, "GL_EXT_texture_env_combine")) return;       /* reported: nothing to refuse */
    G(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE); CHECK(err() == GL_INVALID_ENUM);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE4_NV); CHECK(err() == GL_INVALID_ENUM);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_ADD); CHECK(err() == GL_INVALID_ENUM);
    G(TexEnvf)(GL_TEXTURE_ENV, GL_RGB_SCALE, 2.0f); CHECK(err() == GL_INVALID_ENUM);
    G(GetTexEnviv)(GL_TEXTURE_ENV, GL_COMBINE_RGB, &v); CHECK(err() == GL_INVALID_ENUM && v == 7);
    G(TexEnvf)(GL_TEXTURE_FILTER_CONTROL_EXT, GL_TEXTURE_LOD_BIAS_EXT, 1.0f); CHECK(err() == GL_INVALID_ENUM);
    G(GetTexEnvfv)(GL_TEXTURE_FILTER_CONTROL_EXT, GL_TEXTURE_LOD_BIAS_EXT, &f); CHECK(err() == GL_INVALID_ENUM && f == 7.0f);
    G(GetFloatv)(GL_MAX_TEXTURE_LOD_BIAS_EXT, &f); CHECK(err() == GL_INVALID_ENUM);
    CHECK(C->env_mode[0] == GL_MODULATE && C->lod_bias[0] == 0.0f);
    /* GL 1.1's glGetTexEnv is there without any extension */
    G(GetTexEnviv)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, &v); CHECK(err() == GL_NO_ERROR && v == GL_MODULATE);
}

/* ------------------------------------------------------------ the mapping */

static void set_func(GLenum mode, GLenum rgb, GLenum alpha, u32 rs, u32 as)
{
    G(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, (GLint)mode);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_COMBINE_RGB, (GLint)rgb);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, (GLint)alpha);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_RGB_SCALE, 1 << rs);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_ALPHA_SCALE, 1 << as);
}

/* Which stage operation carries each function at each scale: Direct3D's
 * own where it has one (every function at scale 1, MODULATE at 2 and 4,
 * ADD_SIGNED at 2), the stage's shift for the rest, combine4's two sums
 * as the generators' OpenGL operations */
static void mapping(void)
{
    static const struct { GLenum mode, func; u32 op[3], shift[3]; } m[] = {
        { GL_COMBINE, GL_REPLACE, { FF_D3DTOP_SELECTARG1, FF_D3DTOP_SELECTARG1, FF_D3DTOP_SELECTARG1 }, { 0, 1, 2 } },
        { GL_COMBINE, GL_MODULATE, { FF_D3DTOP_MODULATE, FF_D3DTOP_MODULATE2X, FF_D3DTOP_MODULATE4X }, { 0, 0, 0 } },
        { GL_COMBINE, GL_ADD, { FF_D3DTOP_ADD, FF_D3DTOP_ADD, FF_D3DTOP_ADD }, { 0, 1, 2 } },
        { GL_COMBINE, GL_ADD_SIGNED, { FF_D3DTOP_ADDSIGNED, FF_D3DTOP_ADDSIGNED2X, FF_D3DTOP_ADDSIGNED }, { 0, 0, 2 } },
        { GL_COMBINE, GL_SUBTRACT, { FF_D3DTOP_SUBTRACT, FF_D3DTOP_SUBTRACT, FF_D3DTOP_SUBTRACT }, { 0, 1, 2 } },
        { GL_COMBINE, GL_INTERPOLATE, { FF_D3DTOP_LERP, FF_D3DTOP_LERP, FF_D3DTOP_LERP }, { 0, 1, 2 } },
        { GL_COMBINE4_NV, GL_REPLACE, { FF_D3DTOP_SELECTARG1, FF_D3DTOP_SELECTARG1, FF_D3DTOP_SELECTARG1 }, { 0, 1, 2 } },
        { GL_COMBINE4_NV, GL_MODULATE, { FF_D3DTOP_MODULATE, FF_D3DTOP_MODULATE2X, FF_D3DTOP_MODULATE4X }, { 0, 0, 0 } },
        { GL_COMBINE4_NV, GL_ADD, { FF_TOP_GL_ADD4, FF_TOP_GL_ADD4, FF_TOP_GL_ADD4 }, { 0, 1, 2 } },
        { GL_COMBINE4_NV, GL_ADD_SIGNED, { FF_TOP_GL_ADD4SIGNED, FF_TOP_GL_ADD4SIGNED, FF_TOP_GL_ADD4SIGNED }, { 0, 1, 2 } },
        { GL_COMBINE4_NV, GL_INTERPOLATE, { FF_D3DTOP_LERP, FF_D3DTOP_LERP, FF_D3DTOP_LERP }, { 0, 1, 2 } },
    };
    u32 i, s;
    struct ffvs_key vk;
    struct ffps_key pk;
    C->unit_on[0] = 1; C->unit_on[1] = 0;
    C->unit_base[0] = GL_BASE_RGBA;
    for (i = 0; i < sizeof m / sizeof m[0]; i++)
        for (s = 0; s < 3; s++) {
            set_func(m[i].mode, m[i].func, m[i].func, s, 2 - s);
            gl_ffmap_keys(C, &vk, &pk);
            CHECKF(pk.nstages == 1 && pk.st[0].cop == m[i].op[s] && pk.st[0].cshift == m[i].shift[s] &&
                   pk.st[0].aop == m[i].op[2 - s] && pk.st[0].ashift == m[i].shift[2 - s],
                   "mode %x function %x scale %u: colour op %u shift %u, alpha op %u shift %u", m[i].mode, m[i].func,
                   1u << s, pk.st[0].cop, pk.st[0].cshift, pk.st[0].aop, pk.st[0].ashift);
        }
    /* GL 1.3's dot3: GL_DOT3_RGB the generators' FF_TOP_GL_DOT3RGB (the
     * colour only, the alpha its own function's), GL_DOT3_RGBA Direct3D's
     * DOTPRODUCT3 with the alpha the dot product at GL_ALPHA_SCALE whatever
     * GL_COMBINE_ALPHA is (combine4's mode the same) */
    for (i = 0; i < 2; i++)
        for (s = 0; s < 3; s++) {
            GLenum mode = i ? GL_COMBINE4_NV : GL_COMBINE;
            set_func(mode, GL_DOT3_RGB, GL_ADD, s, 2 - s);
            gl_ffmap_keys(C, &vk, &pk);
            CHECKF(pk.st[0].cop == FF_TOP_GL_DOT3RGB && pk.st[0].cshift == s &&
                   pk.st[0].aop == (i ? FF_TOP_GL_ADD4 : FF_D3DTOP_ADD) && pk.st[0].ashift == 2 - s &&
                   pk.st[0].carg1 == FF_D3DTA_TEXTURE && pk.st[0].carg2 == FF_D3DTA_CURRENT,
                   "GL_DOT3_RGB scale %u: colour op %u shift %u, alpha op %u shift %u", 1u << s, pk.st[0].cop,
                   pk.st[0].cshift, pk.st[0].aop, pk.st[0].ashift);
            set_func(mode, GL_DOT3_RGBA, GL_MODULATE, s, 2 - s);
            gl_ffmap_keys(C, &vk, &pk);
            CHECKF(pk.st[0].cop == FF_D3DTOP_DOTPRODUCT3 && pk.st[0].cshift == s && pk.st[0].aop == FF_D3DTOP_DOTPRODUCT3 &&
                   pk.st[0].ashift == 2 - s && pk.st[0].aarg1 == pk.st[0].carg1 && pk.st[0].aarg2 == pk.st[0].carg2,
                   "GL_DOT3_RGBA scale %u: colour op %u shift %u, alpha op %u shift %u", 1u << s, pk.st[0].cop,
                   pk.st[0].cshift, pk.st[0].aop, pk.st[0].ashift);
        }
    /* the arguments: the defaults in GL_MODULATE are texture times previous */
    G(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_MODULATE);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_MODULATE);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_RGB_SCALE, 1);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_ALPHA_SCALE, 1);
    gl_ffmap_keys(C, &vk, &pk);
    CHECK(pk.st[0].carg1 == FF_D3DTA_TEXTURE && pk.st[0].carg2 == FF_D3DTA_CURRENT && pk.st[0].carg0 == 0 &&
          pk.st[0].carg3 == 0 && pk.st[0].aarg1 == FF_D3DTA_TEXTURE && pk.st[0].aarg2 == FF_D3DTA_CURRENT &&
          pk.st[0].tex == IR_TEX_2D);
    /* GL_INTERPOLATE: Arg2 is the stage's arg0; the operands as modifiers */
    G(TexEnvi)(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_INTERPOLATE);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_PRIMARY_COLOR);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_OPERAND0_RGB, GL_ONE_MINUS_SRC_COLOR);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE1_RGB, GL_CONSTANT);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_OPERAND1_RGB, GL_SRC_ALPHA);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE2_RGB, GL_PREVIOUS);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_OPERAND2_RGB, GL_ONE_MINUS_SRC_ALPHA);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_REPLACE);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE0_ALPHA, GL_CONSTANT);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_OPERAND0_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    gl_ffmap_keys(C, &vk, &pk);
    CHECK(pk.st[0].cop == FF_D3DTOP_LERP && pk.st[0].carg1 == (FF_D3DTA_DIFFUSE | FF_D3DTA_COMPLEMENT) &&
          pk.st[0].carg2 == (FF_D3DTA_CONSTANT | FF_D3DTA_ALPHAREPLICATE) &&
          pk.st[0].carg0 == (FF_D3DTA_CURRENT | FF_D3DTA_COMPLEMENT | FF_D3DTA_ALPHAREPLICATE));
    /* no argument reads the texture: the stage does not sample, the
     * vertex program writes no coordinates for it */
    CHECK(pk.st[0].aop == FF_D3DTOP_SELECTARG1 && pk.st[0].tex == 0 && vk.tc_out_mask == 0);
    /* combine4: GL_ZERO, another unit's texture (which samples for it) */
    C->unit_on[1] = 1;
    C->unit_base[1] = GL_BASE_RGB;
    G(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE4_NV);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_ADD);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_TEXTURE1_ARB);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_OPERAND0_RGB, GL_SRC_COLOR);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE1_RGB, GL_ZERO);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_OPERAND1_RGB, GL_ONE_MINUS_SRC_COLOR);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE2_RGB, GL_TEXTURE0_ARB);    /* the unit's own: plain TEXTURE */
    G(TexEnvi)(GL_TEXTURE_ENV, GL_OPERAND2_RGB, GL_SRC_COLOR);
    X(ActiveTextureARB)(GL_TEXTURE1_ARB);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_REPLACE);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_PREVIOUS);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_REPLACE);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE0_ALPHA, GL_PREVIOUS);
    X(ActiveTextureARB)(GL_TEXTURE0_ARB);
    gl_ffmap_keys(C, &vk, &pk);
    CHECK(pk.nstages == 2 && pk.st[0].cop == FF_TOP_GL_ADD4 && pk.st[0].carg0 == FF_TA_GL_TEX0 + 1 &&
          pk.st[0].carg1 == (FF_TA_GL_ZERO | FF_D3DTA_COMPLEMENT) && pk.st[0].carg2 == FF_D3DTA_TEXTURE &&
          pk.st[0].carg3 == (FF_TA_GL_ZERO | FF_D3DTA_COMPLEMENT));
    CHECK(pk.st[0].tex == IR_TEX_2D && pk.st[1].tex == IR_TEX_2D && pk.st[1].cop == FF_D3DTOP_SELECTARG1 &&
          vk.tc_out_mask == 3);
    /* GL 1.4's crossbar (3.8.13): the same under GL_COMBINE, unit 1 reading
     * unit 0's texture as an alpha source while unit 0 reads none of its
     * own (unit 0 samples for unit 1, at its own coordinates) */
    CHECK(gl_has_crossbar());
    set_func(GL_COMBINE, GL_REPLACE, GL_REPLACE, 0, 0);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_TEXTURE1_ARB);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE0_ALPHA, GL_PRIMARY_COLOR);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_OPERAND0_ALPHA, GL_SRC_ALPHA);
    X(ActiveTextureARB)(GL_TEXTURE1_ARB);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_MODULATE);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_PREVIOUS);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE1_RGB, GL_PREVIOUS);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE0_ALPHA, GL_TEXTURE0_ARB);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_OPERAND0_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    X(ActiveTextureARB)(GL_TEXTURE0_ARB);
    gl_ffmap_keys(C, &vk, &pk);
    CHECKF(pk.nstages == 2 && pk.st[0].cop == FF_D3DTOP_SELECTARG1 && pk.st[0].carg1 == FF_TA_GL_TEX0 + 1 &&
          pk.st[0].aarg1 == FF_D3DTA_DIFFUSE && pk.st[1].aop == FF_D3DTOP_SELECTARG1 &&
          pk.st[1].aarg1 == (FF_TA_GL_TEX0 | FF_D3DTA_COMPLEMENT),
           "crossbar under GL_COMBINE: %u stages, stage 0 %u %x alpha %u %x, stage 1 alpha %u %x", pk.nstages,
           pk.st[0].cop, pk.st[0].carg1, pk.st[0].aop, pk.st[0].aarg1, pk.st[1].aop, pk.st[1].aarg1);
    CHECK(pk.st[0].tex == IR_TEX_2D && pk.st[1].tex == IR_TEX_2D && vk.tc_out_mask == 3);
    /* unit 1 off (D14): nothing samples for unit 0's GL_TEXTURE1 source, one stage */
    C->unit_on[1] = 0;
    gl_ffmap_keys(C, &vk, &pk);
    CHECK(pk.nstages == 1 && pk.st[0].carg1 == FF_TA_GL_TEX0 + 1 && pk.st[0].tex == 0 && vk.tc_out_mask == 0);
    CHECK(err() == GL_NO_ERROR);
}

/* ------------------------------------------------------------ the result in the interpreter */

/* a texel of base `base` as its TIC swizzle delivers it from bytes b, which
 * is the extensions' table of texture source colours: (0, 0, 0, At),
 * (Lt, Lt, Lt, 1), (Lt, Lt, Lt, At), (It, It, It, It), (Rt, Gt, Bt, 1),
 * (Rt, Gt, Bt, At) */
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
    for (k = 0; k < 4; k++) hw[k] = (float)gl[k];
}

/* what the reference knows of a unit */
struct runit {
    GLenum mode;                        /* GL_MODULATE, GL_COMBINE, GL_COMBINE4_NV */
    GLenum func[2], src[2][4], op[2][4];/* [0] colour, [1] alpha */
    u32 scale[2];
    u32 base;
    double tex[4], cc[4];
};

/* ARB_texture_env_combine: "Arg<n>" from SOURCE<n> and OPERAND<n>; channel
 * k of the colour arguments, the alpha argument for k == 3 */
static double ref_arg(const struct runit *un, const struct runit *all, int k, u32 n, const double *prim, const double *prev)
{
    int al = k == 3;
    GLenum src = un->src[al][n], op = un->op[al][n];
    const double *c;
    double zero[4] = { 0, 0, 0, 0 }, v;
    switch (src) {
    case GL_TEXTURE: c = un->tex; break;
    case GL_CONSTANT: c = un->cc; break;
    case GL_PRIMARY_COLOR: c = prim; break;
    case GL_PREVIOUS: c = prev; break;
    case GL_ZERO: c = zero; break;
    default: c = all[src - GL_TEXTURE0_ARB].tex; break;
    }
    v = op == GL_SRC_COLOR || op == GL_ONE_MINUS_SRC_COLOR ? c[k] : c[3];
    return op == GL_ONE_MINUS_SRC_COLOR || op == GL_ONE_MINUS_SRC_ALPHA ? 1 - v : v;
}

static void ref_unit(const struct runit *un, const struct runit *all, const double *prim, const double *prev, double *o)
{
    int k, j;
    double dot = 0;
    if (un->mode == GL_MODULATE) {      /* GL 1.1 table 3.11 by the source colours above */
        for (k = 0; k < 3; k++) o[k] = un->base == GL_BASE_ALPHA ? prev[k] : prev[k] * un->tex[k];
        o[3] = prev[3] * un->tex[3];
        return;
    }
    /* GL 1.3 table 3.24: 4 ((Arg0r - 0.5)(Arg1r - 0.5) + ...g + ...b) of
     * the RGB arguments, "placed into each of the 3 (RGB) or 4 (RGBA)
     * components"; COMBINE_ALPHA's result ignored for DOT3_RGBA */
    for (j = 0; j < 3; j++)
        dot += (ref_arg(un, all, j, 0, prim, prev) - 0.5) * (ref_arg(un, all, j, 1, prim, prev) - 0.5);
    dot *= 4;
    for (k = 0; k < 4; k++) {
        int al = k == 3;
        double a0 = ref_arg(un, all, k, 0, prim, prev), a1 = ref_arg(un, all, k, 1, prim, prev);
        double a2 = ref_arg(un, all, k, 2, prim, prev), a3 = ref_arg(un, all, k, 3, prim, prev), v;
        int four = un->mode == GL_COMBINE4_NV;
        GLenum f = un->func[al];
        if (un->func[0] == GL_DOT3_RGBA || (!al && un->func[0] == GL_DOT3_RGB)) f = GL_DOT3_RGB;
        switch (f) {
        case GL_DOT3_RGB: v = dot; break;
        case GL_REPLACE: v = a0; break;
        case GL_MODULATE: v = a0 * a1; break;
        case GL_ADD: v = four ? a0 * a1 + a2 * a3 : a0 + a1; break;
        case GL_ADD_SIGNED: v = four ? a0 * a1 + a2 * a3 - 0.5 : a0 + a1 - 0.5; break;
        case GL_SUBTRACT: v = a0 - a1; break;
        default: v = a0 * a2 + a1 * (1 - a2); break;        /* GL_INTERPOLATE */
        }
        v *= un->scale[al];             /* "multiplied by RGB_SCALE / ALPHA_SCALE and clamped to [0, 1]" */
        o[k] = v < 0 ? 0 : v > 1 ? 1 : v;
    }
}

static GLenum pick(const GLenum *list, u32 n) { return list[(u32)rand() % n]; }

/* sets unit u's environment through the entries and records it in r:
 * allow 0 GL_COMBINE's own sources, 1 combine4 (its mode, GL_ZERO and the
 * units' textures), 2 GL 1.4's crossbar (GL_COMBINE with the units'
 * textures, no GL_ZERO) */
static void random_unit(u32 u, struct runit *r, int allow)
{
    static const GLenum xsrcs[6] = { GL_TEXTURE, GL_CONSTANT, GL_PRIMARY_COLOR, GL_PREVIOUS, GL_TEXTURE0_ARB,
                                     GL_TEXTURE1_ARB };
    int allow4 = allow == 1;
    /* the RGB function's list has GL 1.3's two dot3 ones at its end */
    static const GLenum funcs[8] = { GL_REPLACE, GL_MODULATE, GL_ADD, GL_ADD_SIGNED, GL_INTERPOLATE, GL_SUBTRACT,
                                     GL_DOT3_RGB, GL_DOT3_RGBA };
    static const GLenum srcs[7] = { GL_TEXTURE, GL_CONSTANT, GL_PRIMARY_COLOR, GL_PREVIOUS, GL_ZERO, GL_TEXTURE0_ARB,
                                    GL_TEXTURE1_ARB };
    static const GLenum ops[4] = { GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_SRC_COLOR, GL_ONE_MINUS_SRC_COLOR };
    u32 n, al, m = (u32)rand() % 8;
    X(ActiveTextureARB)(GL_TEXTURE0_ARB + u);
    r->mode = m == 0 ? GL_MODULATE : m < 5 || !allow4 ? GL_COMBINE : GL_COMBINE4_NV;
    G(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, (GLint)r->mode);
    for (al = 0; al < 2; al++) {
        r->func[al] = pick(funcs, al ? 6 : 8);
        r->scale[al] = 1u << ((u32)rand() % 3);
        G(TexEnvi)(GL_TEXTURE_ENV, al ? GL_COMBINE_ALPHA : GL_COMBINE_RGB, (GLint)r->func[al]);
        G(TexEnvi)(GL_TEXTURE_ENV, al ? GL_ALPHA_SCALE : GL_RGB_SCALE, (GLint)r->scale[al]);
        for (n = 0; n < 4; n++) {
            r->src[al][n] = allow == 2 ? pick(xsrcs, 6) : pick(srcs, allow4 ? 7 : 4);
            r->op[al][n] = pick(ops, al ? 2 : 4);
            G(TexEnvi)(GL_TEXTURE_ENV, (al ? GL_SOURCE0_ALPHA : GL_SOURCE0_RGB) + n, (GLint)r->src[al][n]);
            G(TexEnvi)(GL_TEXTURE_ENV, (al ? GL_OPERAND0_ALPHA : GL_OPERAND0_RGB) + n, (GLint)r->op[al][n]);
        }
    }
    X(ActiveTextureARB)(GL_TEXTURE0_ARB);
}

/* runs the program of the context's state on a fragment `frag` with texel
 * hw[u] on sampler u; 0, or non-zero (reported) */
static int run(const float *frag, float (*hw)[4], float *out, struct ffps_key *pk_out)
{
    struct ffvs_key vk;
    struct ffps_key pk;
    struct sh_ir_module mod;
    struct sh_interp_io io;
    struct sh_diag d;
    struct sh_texture tx[2];
    static GLfloat k[16][4];
    u32 i, u;
    s32 oc;
    gl_ffmap_keys(C, &vk, &pk);
    if (pk_out) *pk_out = pk;
    if (sh_build_ffps(&pk, &mod, &d) != SH_OK) {
        CHECKF(0, "ffps: %s", d.msg);
        return 1;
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
        CHECKF(0, "interp: %s", d.msg);
        ir_module_fini(&mod);
        return 1;
    }
    memcpy(out, io.outputs[oc], 16);
    ir_module_fini(&mod);
    return 0;
}

static void describe(const struct runit *r, char *o, size_t n)
{
    snprintf(o, n, "mode %x rgb %x x%u (%x/%x %x/%x %x/%x %x/%x) alpha %x x%u (%x/%x %x/%x %x/%x %x/%x) base %u", r->mode,
             r->func[0], r->scale[0], r->src[0][0], r->op[0][0], r->src[0][1], r->op[0][1], r->src[0][2], r->op[0][2],
             r->src[0][3], r->op[0][3], r->func[1], r->scale[1], r->src[1][0], r->op[1][0], r->src[1][1], r->op[1][1],
             r->src[1][2], r->op[1][2], r->src[1][3], r->op[1][3], r->base);
}

static void results(void)
{
    u32 trial, runs = 0, units2 = 0, with4 = 0, shifted = 0, dot3 = 0, xbar = 0, d14 = 0;
    srand(18);
    for (trial = 0; trial < 30000; trial++) {
        struct runit r[2];
        struct ffps_key pk;
        float hw[2][4], frag[4], out[4];
        double fr[4], mid[4], want[4];
        u8 bytes[4];
        u32 i, u, al, n, two = trial % 3 != 0, allow = trial % 2 ? 1u : (trial / 2) % 2 ? 2u : 0u;
        char what[2][320];
        memset(r, 0, sizeof r);
        for (u = 0; u < 2; u++) {
            /* small values in half the trials, so that the scales show before the clamp does */
            for (i = 0; i < 4; i++) bytes[i] = (u8)(trial & 4 ? rand() & 255 : rand() & 63);
            r[u].base = GL_BASE_ALPHA + (u32)rand() % 6;
            texel(r[u].base, bytes, hw[u], r[u].tex);
            for (i = 0; i < 4; i++) {
                C->env_color[u][i] = (float)((trial & 8 ? rand() & 255 : rand() & 63) / 255.0);
                r[u].cc[i] = C->env_color[u][i];
            }
            C->unit_base[u] = (u8)r[u].base;
        }
        for (i = 0; i < 4; i++) {
            frag[i] = (float)((trial & 16 ? rand() & 255 : rand() & 63) / 255.0);
            fr[i] = frag[i];
        }
        C->unit_on[0] = 1;
        C->unit_on[1] = (u8)two;
        random_unit(0, &r[0], (int)allow);
        random_unit(1, &r[1], (int)allow);
        if (!two) {
            /* a unit that is off: its texture as a GL_TEXTUREn_ARB source is
             * undefined (1.4 3.8.13); gl/ reads (0, 0, 0, 1), not sampled
             * (docs/history/plans/gl14-plan.md D14) */
            r[1].tex[0] = r[1].tex[1] = r[1].tex[2] = 0;
            r[1].tex[3] = 1;
        }
        if (run(frag, hw, out, &pk)) continue;
        for (al = 0; al < 2; al++)
            for (n = 0; n < 4; n++) {
                d14 += !two && r[0].mode != GL_MODULATE && r[0].src[al][n] == GL_TEXTURE1_ARB;
                xbar += allow == 2 && ((r[0].mode == GL_COMBINE && r[0].src[al][n] >= GL_TEXTURE0_ARB) ||
                                       (two && r[1].mode == GL_COMBINE && r[1].src[al][n] >= GL_TEXTURE0_ARB));
            }
        ref_unit(&r[0], r, fr, fr, mid);
        if (two) ref_unit(&r[1], r, fr, mid, want);
        else memcpy(want, mid, sizeof want);
        describe(&r[0], what[0], sizeof what[0]);
        describe(&r[1], what[1], sizeof what[1]);
        for (i = 0; i < 4; i++)
            CHECKF(fabs(out[i] - want[i]) < 2e-5, "unit 0 %s%s%s: component %u is %f, the extension says %f", what[0],
                   two ? "; unit 1 " : "", two ? what[1] : "", i, out[i], want[i]);
        CHECK(pk.nstages == (two ? 2u : 1u));
        runs++;
        units2 += two;
        with4 += r[0].mode == GL_COMBINE4_NV || (two && r[1].mode == GL_COMBINE4_NV);
        shifted += pk.st[0].cshift || pk.st[0].ashift || pk.st[1].cshift || pk.st[1].ashift;
        dot3 += (r[0].mode != GL_MODULATE && (r[0].func[0] == GL_DOT3_RGB || r[0].func[0] == GL_DOT3_RGBA)) ||
                (two && r[1].mode != GL_MODULATE && (r[1].func[0] == GL_DOT3_RGB || r[1].func[0] == GL_DOT3_RGBA));
    }
    printf("test_gl_combine: %u combine programs run (%u on two units, %u with combine4, %u with a shifted stage, "
           "%u with dot3; %u crossbar sources under GL_COMBINE, %u of a unit that is off)\n", runs, units2, with4,
           shifted, dot3, xbar, d14);
    CHECK(runs > 25000 && with4 > 3000 && shifted > 5000 && dot3 > 5000 && xbar > 5000 && d14 > 1000);
    /* Unreal Tournament's three environments (docs/software.md): the
     * lightmap unit's modulate at twice, the "memorized" interpolation by
     * the previous alpha, and combine4's fog map (previous times one minus
     * the texture's alpha plus the texture) */
    {
        struct runit r[2];
        float hw[2][4] = { { 0.4f, 0.3f, 0.2f, 0.5f }, { 0.6f, 0.7f, 0.9f, 0.25f } }, frag[4] = { 0.5f, 0.8f, 0.3f, 0.6f };
        float out[4];
        u32 k;
        memset(r, 0, sizeof r);
        C->unit_on[0] = C->unit_on[1] = 1;
        C->unit_base[0] = C->unit_base[1] = GL_BASE_RGBA;
        G(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        X(ActiveTextureARB)(GL_TEXTURE1_ARB);
        set_func(GL_COMBINE, GL_MODULATE, GL_MODULATE, 1, 0);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_TEXTURE);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_OPERAND0_RGB, GL_SRC_COLOR);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE1_RGB, GL_PREVIOUS);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_OPERAND1_RGB, GL_SRC_COLOR);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE0_ALPHA, GL_TEXTURE);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_OPERAND0_ALPHA, GL_SRC_ALPHA);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE1_ALPHA, GL_PREVIOUS);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_OPERAND1_ALPHA, GL_SRC_ALPHA);
        if (!run(frag, hw, out, NULL))
            for (k = 0; k < 4; k++) {
                double v = (double)frag[k] * hw[0][k] * hw[1][k] * (k < 3 ? 2 : 1);
                CHECKF(fabs(out[k] - (v > 1 ? 1 : v)) < 1e-5, "modulate at twice: component %u is %f", k, out[k]);
            }
        /* memorized: Ct Ap + Cf (1 - Ap), alpha At */
        set_func(GL_COMBINE, GL_INTERPOLATE, GL_REPLACE, 0, 0);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE1_RGB, GL_PRIMARY_COLOR);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE2_RGB, GL_PREVIOUS);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_OPERAND2_RGB, GL_SRC_ALPHA);
        if (!run(frag, hw, out, NULL)) {
            double pa = (double)frag[3] * hw[0][3];
            for (k = 0; k < 3; k++)
                CHECKF(fabs(out[k] - (hw[1][k] * pa + frag[k] * (1 - pa))) < 1e-5, "memorized: component %u is %f", k, out[k]);
            CHECK(fabs(out[3] - hw[1][3]) < 1e-6);
        }
        /* highlighted: Cp (1 - At) + Ct, alpha Ap */
        set_func(GL_COMBINE4_NV, GL_ADD, GL_ADD, 0, 0);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_PREVIOUS);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE1_RGB, GL_TEXTURE);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_OPERAND1_RGB, GL_ONE_MINUS_SRC_ALPHA);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE2_RGB, GL_TEXTURE);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_OPERAND2_RGB, GL_SRC_COLOR);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE3_RGB_NV, GL_ZERO);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_OPERAND3_RGB_NV, GL_ONE_MINUS_SRC_COLOR);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE0_ALPHA, GL_ZERO);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE1_ALPHA, GL_PREVIOUS);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE2_ALPHA, GL_PREVIOUS);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_OPERAND2_ALPHA, GL_SRC_ALPHA);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE3_ALPHA_NV, GL_ZERO);
        G(TexEnvi)(GL_TEXTURE_ENV, GL_OPERAND3_ALPHA_NV, GL_ONE_MINUS_SRC_ALPHA);
        if (!run(frag, hw, out, NULL)) {
            for (k = 0; k < 3; k++) {
                double v = (double)frag[k] * hw[0][k] * (1 - hw[1][3]) + hw[1][k];
                CHECKF(fabs(out[k] - (v > 1 ? 1 : v)) < 1e-5, "highlighted: component %u is %f", k, out[k]);
            }
            CHECK(fabs(out[3] - (double)frag[3] * hw[0][3]) < 1e-6);
        }
        X(ActiveTextureARB)(GL_TEXTURE0_ARB);
    }
    C->unit_on[0] = C->unit_on[1] = 0;
    CHECK(err() == GL_NO_ERROR);
}

/* ------------------------------------------------------------ the LOD bias */

/* the bias field of the TSC entry the last draw bound for unit u (13 bits
 * at bit 12 of word 1, two's complement in 1/256) */
static s32 tsc_bias(u32 u)
{
    const struct gl_texobj *t = C->bound[u];
    u32 f;
    if (!C->unit_on[u]) return 99999;
    f = (gl_scr.tsc_tab[t->tsc][1] >> 12) & 0x1fffu;
    return f & 0x1000u ? (s32)f - 0x2000 : (s32)f;
}

static void draw(void)
{
    G(Begin)(GL_TRIANGLES);
    G(TexCoord2f)(0, 0); G(Vertex2f)(0, 0);
    G(TexCoord2f)(1, 0); G(Vertex2f)(1, 0);
    G(TexCoord2f)(1, 1); G(Vertex2f)(1, 1);
    G(End)();
    G(Flush)();
}

static void lod_bias(void)
{
    static const struct { GLfloat b; s32 field; } v[8] = { { 0.0f, 0 }, { 1.0f, 256 }, { -1.0f, -256 }, { 0.5f, 128 },
        { -2.25f, -576 }, { 15.0f, 3840 }, { 100.0f, 3840 }, { -100.0f, -3840 } };
    GLfloat f = -1.0f;
    GLint iv = -1, l;
    u32 i, bound;
    G(GetFloatv)(GL_MAX_TEXTURE_LOD_BIAS_EXT, &f);
    CHECK(err() == GL_NO_ERROR && f == 15.0f);
    G(GetTexEnvfv)(GL_TEXTURE_FILTER_CONTROL_EXT, GL_TEXTURE_LOD_BIAS_EXT, &f);
    CHECK(err() == GL_NO_ERROR && f == 0.0f);
    G(Enable)(GL_TEXTURE_2D);
    G(BindTexture)(GL_TEXTURE_2D, 3);
    for (l = 0; l < 5; l++)
        G(TexImage2D)(GL_TEXTURE_2D, l, GL_RGBA, 16 >> l, 16 >> l, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    for (i = 0; i < 8; i++) {
        G(TexEnvf)(GL_TEXTURE_FILTER_CONTROL_EXT, GL_TEXTURE_LOD_BIAS_EXT, v[i].b);
        G(GetTexEnvfv)(GL_TEXTURE_FILTER_CONTROL_EXT, GL_TEXTURE_LOD_BIAS_EXT, &f);
        CHECK(err() == GL_NO_ERROR && f == v[i].b);     /* kept as given, clamped when used */
        draw();
        CHECKF(tsc_bias(0) == v[i].field, "bias %g: TSC field %d, want %d", v[i].b, tsc_bias(0), v[i].field);
    }
    G(TexEnvi)(GL_TEXTURE_FILTER_CONTROL_EXT, GL_TEXTURE_LOD_BIAS_EXT, 2);
    G(GetTexEnviv)(GL_TEXTURE_FILTER_CONTROL_EXT, GL_TEXTURE_LOD_BIAS_EXT, &iv);
    CHECK(err() == GL_NO_ERROR && iv == 2);
    /* each unit its own, on the same texture: two entries, bound again
     * when a unit's bias changes and only then */
    X(ActiveTextureARB)(GL_TEXTURE1_ARB);
    G(GetTexEnvfv)(GL_TEXTURE_FILTER_CONTROL_EXT, GL_TEXTURE_LOD_BIAS_EXT, &f);
    CHECK(f == 0.0f);
    G(TexEnvf)(GL_TEXTURE_FILTER_CONTROL_EXT, GL_TEXTURE_LOD_BIAS_EXT, -0.5f);
    G(Enable)(GL_TEXTURE_2D);
    G(BindTexture)(GL_TEXTURE_2D, 4);
    for (l = 0; l < 5; l++)
        G(TexImage2D)(GL_TEXTURE_2D, l, GL_RGBA, 16 >> l, 16 >> l, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    X(ActiveTextureARB)(GL_TEXTURE0_ARB);
    draw();
    CHECK(tsc_bias(0) == 512 && tsc_bias(1) == -128 && C->lod_bias[0] == 2.0f && C->lod_bias[1] == -0.5f);
    fake_log_reset(&F);
    draw();
    bound = fake_count(&F, S3, NV50_3D_BIND_TSC(2));
    CHECK(bound == 0);
    G(TexEnvf)(GL_TEXTURE_FILTER_CONTROL_EXT, GL_TEXTURE_LOD_BIAS_EXT, 2.0f);   /* the same: nothing to do */
    draw();
    CHECK(fake_count(&F, S3, NV50_3D_BIND_TSC(2)) == 0);
    G(TexEnvf)(GL_TEXTURE_FILTER_CONTROL_EXT, GL_TEXTURE_LOD_BIAS_EXT, 3.0f);
    draw();
    CHECK(fake_count(&F, S3, NV50_3D_BIND_TSC(2)) == 1 && tsc_bias(0) == 768 && tsc_bias(1) == -128);
    /* errors */
    G(TexEnvf)(GL_TEXTURE_FILTER_CONTROL_EXT, GL_TEXTURE_ENV_MODE, 1.0f); CHECK(err() == GL_INVALID_ENUM);
    G(GetTexEnvfv)(GL_TEXTURE_FILTER_CONTROL_EXT, GL_TEXTURE_ENV_COLOR, &f); CHECK(err() == GL_INVALID_ENUM);
    G(TexEnvf)(GL_TEXTURE_FILTER_CONTROL_EXT, GL_TEXTURE_LOD_BIAS_EXT, 0.0f);
    X(ActiveTextureARB)(GL_TEXTURE1_ARB);
    G(TexEnvf)(GL_TEXTURE_FILTER_CONTROL_EXT, GL_TEXTURE_LOD_BIAS_EXT, 0.0f);
    G(Disable)(GL_TEXTURE_2D);
    X(ActiveTextureARB)(GL_TEXTURE0_ARB);
    G(Disable)(GL_TEXTURE_2D);
    CHECK(err() == GL_NO_ERROR);
}

/* a draw in combine mode: the programs compile and link on the fake
 * channel, the unit's constant colour is sent */
static void draw_combine(void)
{
    static const u8 px[4] = { 10, 20, 30, 40 };
    static const GLfloat cc[4] = { 0.25f, 0.5f, 0.75f, 1.0f };
    u32 before = gl_scr.ncompiled, draws = F.draw.draws;
    G(Enable)(GL_TEXTURE_2D);
    G(BindTexture)(GL_TEXTURE_2D, 9);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    G(TexEnvfv)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, cc);
    set_func(GL_COMBINE, GL_ADD, GL_SUBTRACT, 2, 1);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_TEXTURE);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_OPERAND0_RGB, GL_SRC_COLOR);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_SOURCE1_RGB, GL_CONSTANT);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_OPERAND1_RGB, GL_SRC_COLOR);
    F.lines = 0;
    draw();
    CHECK(gl_scr.ncompiled > before && F.draw.draws == draws + 1 && gl_scr.fp && !strstr(F.last_line, "does not"));
    set_func(GL_COMBINE4_NV, GL_ADD_SIGNED, GL_ADD, 1, 0);
    draw();
    CHECK(F.draw.draws == draws + 2 && !strstr(F.last_line, "does not"));
    G(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    G(Disable)(GL_TEXTURE_2D);
    CHECK(err() == GL_NO_ERROR);
}

int main(void)
{
    setup_opts = 0;
    if (setup(64, 64, GL_DRV_COLOR_BGRA8, 24, 8)) { printf("test_gl_combine: setup failed\n"); return 1; }
    unreported();
    teardown();
    setup_opts = GL_OPT_EXT_TEST;
    if (setup(64, 64, GL_DRV_COLOR_BGRA8, 24, 8)) { printf("test_gl_combine: setup failed\n"); return 1; }
    state();
    mapping();
    results();
    lod_bias();
    draw_combine();
    teardown();
    return done("test_gl_combine");
}
