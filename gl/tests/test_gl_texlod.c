/* SPDX-License-Identifier: MIT */
/* test_gl_texlod.c - GL_SGIS_texture_lod on the host (G18; GL 1.2's
 * GL_TEXTURE_BASE_LEVEL, GL_TEXTURE_MAX_LEVEL, GL_TEXTURE_MIN_LOD and
 * GL_TEXTURE_MAX_LOD, which Unreal Tournament's renderer sets on every
 * texture whose chain ends before 1 x 1):
 *   - the parameters, their initial values, glGetTexParameter, the errors,
 *     and all of it refused while the extension is not reported;
 *   - completeness: a chain that ends early under a maximum level, a base
 *     level without the levels below it, a base level above the maximum;
 *   - what a draw binds: the TIC entry's first and last level (word 7),
 *     made anew when they change, and the TSC entry's clamp;
 *   - GL_EXT_texture_edge_clamp's GL_CLAMP_TO_EDGE in the TSC entry. */
#include "gltest.h"

#define S3 NV50_SUBCH_3D

static GLenum err(void)
{
    GLenum e = G(GetError)();
    while (G(GetError)() != GL_NO_ERROR) { }
    return e;
}

static GLfloat getf(GLenum pname)
{
    GLfloat v = -7.0f;
    G(GetTexParameterfv)(GL_TEXTURE_2D, pname, &v);
    return v;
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

/* levels lo .. hi of a 16 x 16 chain */
static void levels(GLuint name, int lo, int hi)
{
    int l;
    G(BindTexture)(GL_TEXTURE_2D, name);
    for (l = lo; l <= hi; l++)
        G(TexImage2D)(GL_TEXTURE_2D, l, GL_RGBA, 16 >> l, 16 >> l, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
}

/* word 7 of the TIC entry the last draw bound for unit 0, and the TSC's clamp */
static u32 tic7(void)
{
    const struct gl_texobj *t = C->bound[0];
    if (!C->unit_on[0] || t->tic < 0) return ~0u;
    return ((const u32 *)((const u8 *)gl_scr.txc.cpu + (u32)t->tic * 32))[7];
}

static u32 tsc_lod(void)                /* min in bits 0-11, max in 12-23 of word 2 (4.8 fixed point) */
{
    const struct gl_texobj *t = C->bound[0];
    if (!C->unit_on[0]) return ~0u;
    return gl_scr.tsc_tab[t->tsc][2] & 0xffffffu;
}

static void unreported(void)
{
    GLfloat f = 5.0f;
    if (gl_caps_has_ext("GL_SGIS_texture_lod")) return;     /* in force, named or not (caps.c GL_EXT_SW_GIVE) */
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 3); CHECK(err() == GL_INVALID_ENUM);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 1); CHECK(err() == GL_INVALID_ENUM);
    G(TexParameterf)(GL_TEXTURE_2D, GL_TEXTURE_MIN_LOD, 1.0f); CHECK(err() == GL_INVALID_ENUM);
    G(TexParameterf)(GL_TEXTURE_2D, GL_TEXTURE_MAX_LOD, 1.0f); CHECK(err() == GL_INVALID_ENUM);
    G(GetTexParameterfv)(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, &f); CHECK(err() == GL_INVALID_ENUM && f == 5.0f);
    CHECK(C->bound[0]->max_level == 1000 && C->bound[0]->base_level == 0);
    /* the first refusal is in the log with the parameter and its value */
    CHECK(F.lines >= 1);
}

static void state(void)
{
    GLint iv = 0;
    G(BindTexture)(GL_TEXTURE_2D, 3);
    CHECK(getf(GL_TEXTURE_BASE_LEVEL) == 0.0f && getf(GL_TEXTURE_MAX_LEVEL) == 1000.0f &&
          getf(GL_TEXTURE_MIN_LOD) == -1000.0f && getf(GL_TEXTURE_MAX_LOD) == 1000.0f && err() == GL_NO_ERROR);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 2);
    G(TexParameterf)(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 4.0f);
    G(TexParameterf)(GL_TEXTURE_2D, GL_TEXTURE_MIN_LOD, 0.5f);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MAX_LOD, 3);
    CHECK(getf(GL_TEXTURE_BASE_LEVEL) == 2.0f && getf(GL_TEXTURE_MAX_LEVEL) == 4.0f && getf(GL_TEXTURE_MIN_LOD) == 0.5f &&
          getf(GL_TEXTURE_MAX_LOD) == 3.0f && err() == GL_NO_ERROR);
    G(GetTexParameteriv)(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, &iv); CHECK(iv == 4);
    G(GetTexParameteriv)(GL_TEXTURE_2D, GL_TEXTURE_MIN_LOD, &iv); CHECK(iv == 1);     /* rounded (6.1.2) */
    G(BindTexture)(GL_TEXTURE_2D, 0);
    CHECK(getf(GL_TEXTURE_BASE_LEVEL) == 0.0f && getf(GL_TEXTURE_MAX_LEVEL) == 1000.0f);    /* a texture's own */
    G(BindTexture)(GL_TEXTURE_2D, 3);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, -1); CHECK(err() == GL_INVALID_VALUE);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, -2); CHECK(err() == GL_INVALID_VALUE);
    CHECK(getf(GL_TEXTURE_BASE_LEVEL) == 2.0f && getf(GL_TEXTURE_MAX_LEVEL) == 4.0f);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 100000);
    CHECK(err() == GL_NO_ERROR && getf(GL_TEXTURE_MAX_LEVEL) == 1000.0f);
    G(Begin)(GL_POINTS);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 1);
    G(End)();
    CHECK(err() == GL_INVALID_OPERATION && getf(GL_TEXTURE_MAX_LEVEL) == 1000.0f);
    {
        GLuint t = 3;
        G(DeleteTextures)(1, &t);
    }
}

static void complete(void)
{
    struct gl_texobj *t;
    /* levels 0 .. 2 of five: incomplete, complete under a maximum level of 2, 1, 0 */
    levels(10, 0, 2);
    t = C->bound[0];
    CHECK(!gl_tex_complete(t));
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 2); CHECK(gl_tex_complete(t));
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 3); CHECK(!gl_tex_complete(t));
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0); CHECK(gl_tex_complete(t));
    /* a base level above the maximum level: incomplete with a mipmapping
     * filter (GL 1.2 3.8.10), complete without when the level is there */
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 1); CHECK(!gl_tex_complete(t));
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); CHECK(gl_tex_complete(t));
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 3); CHECK(!gl_tex_complete(t));    /* no level 3 */
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 500); CHECK(!gl_tex_complete(t));
    /* no level below 2: the chain is the size level 2 implies */
    levels(11, 2, 4);
    t = C->bound[0];
    CHECK(!gl_tex_complete(t) && t->w0 == 16 && t->h0 == 16 && t->nlvl == 5);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 2); CHECK(gl_tex_complete(t));
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 1); CHECK(!gl_tex_complete(t));
    CHECK(err() == GL_NO_ERROR);
}

static void bound(void)
{
    G(Enable)(GL_TEXTURE_2D);
    levels(20, 0, 4);
    draw();
    CHECKF(tic7() == (4u << 4 | 0u), "TIC word 7 is %x", tic7());
    CHECKF(tsc_lod() == (0xf00u << 12 | 0u), "TSC clamp is %x", tsc_lod());
    fake_log_reset(&F);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 1);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 3);
    draw();
    CHECKF(tic7() == (3u << 4 | 1u), "TIC word 7 is %x", tic7());
    CHECK(fake_count(&F, S3, NV50_3D_BIND_TIC(2)) == 1);       /* a new entry, bound */
    draw();
    CHECK(fake_count(&F, S3, NV50_3D_BIND_TIC(2)) == 1);
    G(TexParameterf)(GL_TEXTURE_2D, GL_TEXTURE_MIN_LOD, 0.5f);
    G(TexParameterf)(GL_TEXTURE_2D, GL_TEXTURE_MAX_LOD, 1.25f);
    draw();
    CHECKF(tsc_lod() == (0x140u << 12 | 0x080u), "TSC clamp is %x", tsc_lod());
    G(TexParameterf)(GL_TEXTURE_2D, GL_TEXTURE_MIN_LOD, -3.0f);
    G(TexParameterf)(GL_TEXTURE_2D, GL_TEXTURE_MAX_LOD, 99.0f);
    draw();
    CHECKF(tsc_lod() == (0xf00u << 12 | 0u), "TSC clamp is %x", tsc_lod());
    G(TexParameterf)(GL_TEXTURE_2D, GL_TEXTURE_MIN_LOD, 2.0f);  /* above the maximum: the minimum holds */
    G(TexParameterf)(GL_TEXTURE_2D, GL_TEXTURE_MAX_LOD, 1.0f);
    draw();
    CHECKF(tsc_lod() == (0x200u << 12 | 0x200u), "TSC clamp is %x", tsc_lod());
    /* a maximum level beyond the chain: the chain's last; the unit's base
     * format is the base level's */
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 9);
    draw();
    CHECKF(tic7() == (4u << 4 | 1u) && C->unit_base[0] == GL_BASE_RGBA, "TIC word 7 is %x", tic7());
    G(Disable)(GL_TEXTURE_2D);
    CHECK(err() == GL_NO_ERROR);
}

/* GL_EXT_texture_edge_clamp: GL_CLAMP_TO_EDGE is the TSC's clamp-to-edge,
 * also where GL_CLAMP is taken to the letter (GL_OPT_CLAMP_SPEC) */
static void edge(u32 spec)
{
    const struct gl_texobj *t;
    GLint v = 0;
    G(Enable)(GL_TEXTURE_2D);
    levels(30, 0, 4);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
    G(GetTexParameteriv)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, &v);
    CHECK(err() == GL_NO_ERROR && v == GL_CLAMP_TO_EDGE);
    draw();
    t = C->bound[0];
    CHECK(C->unit_on[0] && ((gl_scr.tsc_tab[t->tsc][0] >> NV_TSC_0_ADDRESS_U__SHIFT) & 7) == G3D_WRAP_EDGE);
    CHECK(((gl_scr.tsc_tab[t->tsc][0] >> NV_TSC_0_ADDRESS_V__SHIFT) & 7) == (spec ? G3D_WRAP_CLAMP_GL : G3D_WRAP_EDGE));
    G(Disable)(GL_TEXTURE_2D);
}

int main(void)
{
    setup_opts = 0;
    if (setup(64, 64, GL_DRV_COLOR_BGRA8, 24, 8)) { printf("test_gl_texlod: setup failed\n"); return 1; }
    unreported();
    teardown();
    setup_opts = GL_OPT_EXT_TEST;
    if (setup(64, 64, GL_DRV_COLOR_BGRA8, 24, 8)) { printf("test_gl_texlod: setup failed\n"); return 1; }
    state();
    complete();
    bound();
    edge(0);
    teardown();
    setup_opts = GL_OPT_EXT_TEST | GL_OPT_CLAMP_SPEC;
    if (setup(64, 64, GL_DRV_COLOR_BGRA8, 24, 8)) { printf("test_gl_texlod: setup failed\n"); return 1; }
    edge(1);
    teardown();
    return done("test_gl_texlod");
}
