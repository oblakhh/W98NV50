/* SPDX-License-Identifier: MIT */
/* test_gl_aniso.c - GL_EXT_texture_filter_anisotropic (phase 8 step G10)
 * and glGetTexParameter on the host:
 *   - the parameter's state per texture (1 by default, below 1
 *     GL_INVALID_VALUE, above GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT kept as
 *     the maximum), the limit, glGetTexParameterfv/iv of every parameter
 *     tex.c keeps, the errors;
 *   - what reaches the sampler: the TSC entry a draw binds, its
 *     anisotropy field (word 0 bits 20-22 and the trilinear optimisation,
 *     g3d_tsc_entry, Mesa's encoding) for 1, 2, 4, 8, 16 on a linear
 *     minification, none on a point one;
 *   - the driver's forced anisotropy (gl_os.aniso, the tab's setting):
 *     taken at the next batch, raising a linear minification to it, an
 *     application's higher value kept, point minification left alone, the
 *     application's again at 0;
 *   - the enums refused while caps.c does not report the extension. */
#include "gltest.h"

static GLenum err(void)
{
    GLenum e = G(GetError)();
    while (G(GetError)() != GL_NO_ERROR) { }
    return e;
}

/* the anisotropy field of the TSC entry the last draw bound for unit 0 */
static u32 tsc_aniso(void)
{
    const struct gl_texobj *t = C->bound[0];
    if (!C->unit_on[0]) return 99;      /* nothing bound: the texture is not complete */
    return (gl_scr.tsc_tab[t->tsc][0] >> 20) & 7u;
}

static void draw(void)
{
    G(Begin)(GL_TRIANGLES);
    G(TexCoord2f)(0, 0); G(Vertex2f)(0, 0);
    G(TexCoord2f)(1, 0); G(Vertex2f)(1, 0);
    G(TexCoord2f)(1, 1); G(Vertex2f)(1, 1);
    G(End)();
    G(Flush)();                         /* a kick: the next draw is a new batch */
}

static void state(void)
{
    static const u8 px[16 * 16 * 4] = { 0 };
    GLfloat f[4];
    GLint iv[4];
    G(BindTexture)(GL_TEXTURE_2D, 3);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    G(GetFloatv)(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, f);
    CHECK(err() == GL_NO_ERROR && f[0] == 16.0f);
    G(GetIntegerv)(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, iv);
    CHECK(iv[0] == 16);
    G(GetTexParameterfv)(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, f);
    CHECK(err() == GL_NO_ERROR && f[0] == 1.0f);
    G(TexParameterf)(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, 4.5f);
    G(GetTexParameterfv)(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, f);
    CHECK(f[0] == 4.5f);
    G(GetTexParameteriv)(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, iv);
    CHECK(iv[0] == 5);                  /* rounded to the nearest integer (6.1.2) */
    G(TexParameterf)(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, 0.5f);
    CHECK(err() == GL_INVALID_VALUE);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, 0);
    CHECK(err() == GL_INVALID_VALUE);
    G(GetTexParameterfv)(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, f);
    CHECK(f[0] == 4.5f);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, 64);
    G(GetTexParameterfv)(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, f);
    CHECK(err() == GL_NO_ERROR && f[0] == 16.0f);
    f[0] = 2.0f;
    G(TexParameterfv)(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, f);
    G(GetTexParameterfv)(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, f);
    CHECK(f[0] == 2.0f);
    /* per texture: the default texture keeps its own */
    G(BindTexture)(GL_TEXTURE_2D, 0);
    G(GetTexParameterfv)(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, f);
    CHECK(f[0] == 1.0f && err() == GL_NO_ERROR);
    /* glGetTexParameter of the rest (table 6.15) */
    G(BindTexture)(GL_TEXTURE_2D, 3);
    G(GetTexParameteriv)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, iv); CHECK(iv[0] == GL_NEAREST_MIPMAP_LINEAR);
    G(GetTexParameteriv)(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, iv); CHECK(iv[0] == GL_LINEAR);
    G(GetTexParameteriv)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, iv); CHECK(iv[0] == GL_REPEAT);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
    G(GetTexParameterfv)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, f); CHECK(f[0] == (GLfloat)GL_CLAMP);
    G(GetTexParameteriv)(GL_TEXTURE_2D, GL_TEXTURE_RESIDENT, iv); CHECK(iv[0] == GL_TRUE);
    G(TexParameterf)(GL_TEXTURE_2D, GL_TEXTURE_PRIORITY, 0.25f);
    G(GetTexParameterfv)(GL_TEXTURE_2D, GL_TEXTURE_PRIORITY, f); CHECK(f[0] == 0.25f);
    f[0] = 1.0f; f[1] = 0.5f; f[2] = 0.0f; f[3] = 0.25f;
    G(TexParameterfv)(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, f);
    G(GetTexParameteriv)(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, iv);
    CHECK(iv[0] == 2147483647 && iv[1] > 1073741000 && iv[1] < 1073742000 && iv[2] == 0 && iv[3] > 536870000 &&
          iv[3] < 536871000);
    G(GetTexParameterfv)(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, f);
    CHECK(f[0] == 1.0f && f[1] == 0.5f && f[2] == 0.0f && f[3] == 0.25f);
    CHECK(err() == GL_NO_ERROR);
    /* errors */
    G(GetTexParameterfv)(GL_TEXTURE_2D, GL_TEXTURE_ENV_MODE, f); CHECK(err() == GL_INVALID_ENUM);
    G(GetTexParameterfv)(GL_TEXTURE_ENV, GL_TEXTURE_MIN_FILTER, f); CHECK(err() == GL_INVALID_ENUM);
    G(Begin)(GL_POINTS);
    G(GetTexParameterfv)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, f);
    G(End)();
    CHECK(err() == GL_INVALID_OPERATION);
}

/* what the sampler gets: the TSC field of 1, 2, 4, 8, 16 (Mesa: 2 -> 1,
 * 4 -> 2, 8 -> 4, 16 -> 7), and the forced level */
static void sampler(void)
{
    static const struct { GLfloat a; u32 field; } lv[6] = { { 1, 0 }, { 2, 1 }, { 3, 1 }, { 4, 2 }, { 8, 4 }, { 16, 7 } };
    u32 i;
    GLint l;
    G(Enable)(GL_TEXTURE_2D);
    G(BindTexture)(GL_TEXTURE_2D, 3);
    for (l = 0; l < 5; l++)             /* the whole chain: complete with every filter */
        G(TexImage2D)(GL_TEXTURE_2D, l, GL_RGBA, 16 >> l, 16 >> l, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    for (i = 0; i < 6; i++) {
        G(TexParameterf)(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, lv[i].a);
        draw();
        CHECKF(C->unit_on[0] && tsc_aniso() == lv[i].field, "anisotropy %g: TSC field %u, want %u", lv[i].a, tsc_aniso(),
               lv[i].field);
    }
    /* point minification: none */
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    draw();
    CHECK(tsc_aniso() == 0);
    /* the driver forces 8 from the next batch on: a linear minification at
     * 1 gets 8, one at 16 keeps 16, a point one stays at none */
    F.aniso = 8;
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    G(TexParameterf)(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, 1.0f);
    draw();
    CHECK(gl_scr.aniso_force == 8 && tsc_aniso() == 4);
    CHECK(strstr(F.last_line, "anisotropic filtering: 8 forced") != NULL);
    G(TexParameterf)(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, 16.0f);
    draw();
    CHECK(tsc_aniso() == 7);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_LINEAR);
    draw();
    CHECK(tsc_aniso() == 0);
    /* a texture whose entry was made before the setting changed gets a new one */
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    G(TexParameterf)(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, 1.0f);
    draw();
    CHECK(tsc_aniso() == 4);
    F.aniso = 16;
    draw();
    CHECK(gl_scr.aniso_force == 16 && tsc_aniso() == 7);
    F.aniso = 3;                        /* not a level of the setting: the one below */
    draw();
    CHECK(gl_scr.aniso_force == 2 && tsc_aniso() == 1);
    F.aniso = 0;
    draw();
    CHECK(gl_scr.aniso_force == 0 && tsc_aniso() == 0);
    G(Disable)(GL_TEXTURE_2D);
    CHECK(err() == GL_NO_ERROR);
}

int main(void)
{
    GLfloat f[1] = { 9.0f };
    setup_opts = GL_OPT_EXT_TEST;       /* the extension is pending (caps.c) */
    CHECK(setup(32, 32, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    G(Disable)(GL_DITHER);
    state();
    sampler();
    CHECK(F.bad_headers == 0);
    teardown();
    /* its enums only while caps.c reports it (rule 1) */
    setup_opts = 0;
    CHECK(setup(16, 16, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    {
        int an = gl_caps_has_ext("GL_EXT_texture_filter_anisotropic"), lim = gl_caps_limit(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT) != NULL;
        G(TexParameterf)(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, 2.0f);
        CHECK(err() == (an ? GL_NO_ERROR : GL_INVALID_ENUM));
        G(GetTexParameterfv)(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, f);
        CHECK(an ? err() == GL_NO_ERROR && f[0] == 2.0f : err() == GL_INVALID_ENUM && f[0] == 9.0f);
        f[0] = 9.0f;
        G(GetFloatv)(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, f);
        CHECK(lim ? err() == GL_NO_ERROR && f[0] == 16.0f : err() == GL_INVALID_ENUM && f[0] == 9.0f);
    }
    teardown();
    return done("test_gl_aniso");
}
