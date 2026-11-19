/* SPDX-License-Identifier: MIT */
/*
 * texgen.c - texture coordinate generation (GL 1.1 section 2.10.4;
 * docs/history/plans/opengl-plan.md 5.4, steps G12 and G21): glTexGen and
 * glGetTexGen with table 6.14's initial values, per texture unit (the
 * active one, GL_ARB_multitexture), and the texture matrix's tests the
 * program keys take (ffmap.c).
 *
 * The eye plane is kept as GL defines it, (p1 p2 p3 p4) M^-1 with M the
 * modelview at the glTexGen call, and answered so by glGetTexGen; the
 * object plane as given. What a draw makes of them is ffmap.c's: each
 * enabled component's mode in the vertex key through ff_gl_vertex
 * (shader/frontend/keys.h ffvs_key.tc_glgen), the planes as vertex
 * constants (ffconst.h FFVS_C_TEXGEN), the unit's coordinates with four
 * components, then the texture matrix.
 */
#include "gl_int.h"

void gl_texgen_state_init(struct gl_state *s)
{
    u32 u, c;
    for (u = 0; u < GL_TEX_UNITS; u++)
        for (c = 0; c < 4; c++) {
            s->gen_mode[u][c] = GL_EYE_LINEAR;
            memset(s->gen_obj[u][c], 0, sizeof s->gen_obj[u][c]);
            if (c < 2) s->gen_obj[u][c][c] = 1.0f;     /* s (1, 0, 0, 0), t (0, 1, 0, 0), r and q 0 */
            memcpy(s->gen_eye[u][c], s->gen_obj[u][c], sizeof s->gen_eye[u][c]);
        }
}

/* the component of a coordinate name, -1: none */
static int coord_of(GLenum coord)
{
    if (coord >= GL_S && coord <= GL_Q) return (int)(coord - GL_S);
    return -1;
}

/* a mode component c may have: SPHERE_MAP s and t only (2.10.4);
 * GL_ARB_texture_cube_map's REFLECTION_MAP and NORMAL_MAP s, t and r,
 * while caps.c has the extension */
static int mode_ok(GLenum m, int c)
{
    if (m == GL_OBJECT_LINEAR || m == GL_EYE_LINEAR) return 1;
    if (m == GL_SPHERE_MAP) return c < 2;
    if (m == GL_REFLECTION_MAP_ARB || m == GL_NORMAL_MAP_ARB) return c < 3 && gl_caps_has_ext("GL_ARB_texture_cube_map");
    return 0;
}

static void texgen(struct gl_context *c, GLenum coord, GLenum pname, const GLfloat *v, int vector)
{
    struct gl_state *s = &c->st;
    u32 u = c->active_unit, j;
    int k = coord_of(coord);
    GL_OUTSIDE(c);
    if (k < 0) {
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
    switch (pname) {
    case GL_TEXTURE_GEN_MODE: {
        GLenum m = (GLenum)(GLint)v[0];
        if (!mode_ok(m, k)) break;
        if (s->gen_mode[u][k] != m) c->dirty |= GL_D_PROG | GL_D_VSCONST;
        s->gen_mode[u][k] = m;
        return;
    }
    case GL_OBJECT_PLANE:
        if (!vector) break;
        memcpy(s->gen_obj[u][k], v, sizeof s->gen_obj[u][k]);
        c->dirty |= GL_D_VSCONST;
        return;
    case GL_EYE_PLANE: {
        struct gl_mat inv;
        if (!vector) break;
        gl_mat_invert(&inv, &c->mv[c->mv_n - 1]);   /* a singular modelview: a plane of zeros */
        for (j = 0; j < 4; j++)
            s->gen_eye[u][k][j] = v[0] * inv.m[j * 4 + 0] + v[1] * inv.m[j * 4 + 1] + v[2] * inv.m[j * 4 + 2] +
                                  v[3] * inv.m[j * 4 + 3];
        c->dirty |= GL_D_VSCONST;
        return;
    }
    }
    gl_error(c, GL_INVALID_ENUM);
}

void gli_TexGenf(struct gl_context *c, GLenum coord, GLenum pname, GLfloat param)
{
    GLfloat v[4];
    v[0] = param;
    v[1] = v[2] = v[3] = 0.0f;
    texgen(c, coord, pname, v, 0);
}

void gli_TexGeni(struct gl_context *c, GLenum coord, GLenum pname, GLint param)
{
    gli_TexGenf(c, coord, pname, (GLfloat)param);
}

void gli_TexGend(struct gl_context *c, GLenum coord, GLenum pname, GLdouble param)
{
    gli_TexGenf(c, coord, pname, (GLfloat)param);
}

/* the vector forms: the mode, or a plane of four values */
void gli_TexGenfv(struct gl_context *c, GLenum coord, GLenum pname, const GLfloat *params)
{
    GLfloat v[4];
    u32 i;
    if (!params) return;
    v[0] = params[0];
    v[1] = v[2] = v[3] = 0.0f;
    if (pname != GL_TEXTURE_GEN_MODE)
        for (i = 1; i < 4; i++) v[i] = params[i];
    texgen(c, coord, pname, v, 1);
}

void gli_TexGeniv(struct gl_context *c, GLenum coord, GLenum pname, const GLint *params)
{
    GLfloat v[4];
    u32 i;
    if (!params) return;
    v[0] = (GLfloat)params[0];
    v[1] = v[2] = v[3] = 0.0f;
    if (pname != GL_TEXTURE_GEN_MODE)
        for (i = 1; i < 4; i++) v[i] = (GLfloat)params[i];
    texgen(c, coord, pname, v, 1);
}

void gli_TexGendv(struct gl_context *c, GLenum coord, GLenum pname, const GLdouble *params)
{
    GLfloat v[4];
    u32 i;
    if (!params) return;
    v[0] = (GLfloat)params[0];
    v[1] = v[2] = v[3] = 0.0f;
    if (pname != GL_TEXTURE_GEN_MODE)
        for (i = 1; i < 4; i++) v[i] = (GLfloat)params[i];
    texgen(c, coord, pname, v, 1);
}

/* the values of a parameter (the mode as its enum), their number; 0 and
 * the error if none */
static u32 texgen_get(struct gl_context *c, GLenum coord, GLenum pname, GLdouble *v, int *is_enum)
{
    const struct gl_state *s = &c->st;
    u32 u = c->active_unit, j;
    int k = coord_of(coord);
    if (c->in_begin) {
        gl_error(c, GL_INVALID_OPERATION);
        return 0;
    }
    if (k < 0) {
        gl_error(c, GL_INVALID_ENUM);
        return 0;
    }
    *is_enum = 0;
    switch (pname) {
    case GL_TEXTURE_GEN_MODE:
        v[0] = s->gen_mode[u][k];
        *is_enum = 1;
        return 1;
    case GL_OBJECT_PLANE:
        for (j = 0; j < 4; j++) v[j] = s->gen_obj[u][k][j];
        return 4;
    case GL_EYE_PLANE:
        for (j = 0; j < 4; j++) v[j] = s->gen_eye[u][k][j];
        return 4;
    }
    gl_error(c, GL_INVALID_ENUM);
    return 0;
}

void gli_GetTexGendv(struct gl_context *c, GLenum coord, GLenum pname, GLdouble *params)
{
    GLdouble v[4];
    u32 i, n;
    int e;
    if (!params || !(n = texgen_get(c, coord, pname, v, &e))) return;
    for (i = 0; i < n; i++) params[i] = v[i];
}

void gli_GetTexGenfv(struct gl_context *c, GLenum coord, GLenum pname, GLfloat *params)
{
    GLdouble v[4];
    u32 i, n;
    int e;
    if (!params || !(n = texgen_get(c, coord, pname, v, &e))) return;
    for (i = 0; i < n; i++) params[i] = (GLfloat)v[i];
}

/* 6.1.2: the mode as it is, the planes rounded */
void gli_GetTexGeniv(struct gl_context *c, GLenum coord, GLenum pname, GLint *params)
{
    GLdouble v[4];
    u32 i, n;
    int e;
    if (!params || !(n = texgen_get(c, coord, pname, v, &e))) return;
    for (i = 0; i < n; i++) {
        GLdouble d = e ? v[i] : v[i] < 0 ? v[i] - 0.5 : v[i] + 0.5;
        params[i] = d >= 2147483647.0 ? 2147483647 : d <= -2147483648.0 ? (GLint)0x80000000u : (GLint)d;
    }
}

/* ------------------------------------------------------------ the texture matrix */

int gl_texmat_on(const struct gl_context *c, u32 u)
{
    const GLfloat *m = c->tex[u][c->tex_n[u] - 1].m;
    u32 i;
    for (i = 0; i < 16; i++)
        if (m[i] != ((i % 5) == 0 ? 1.0f : 0.0f)) return 1;
    return 0;
}

/* q' = row 3 . (s, t, r, q): another row 3 than (0, 0, 0, 1) makes q
 * other than 1 where it was 1 */
int gl_texmat_projective(const struct gl_context *c, u32 u)
{
    const GLfloat *m = c->tex[u][c->tex_n[u] - 1].m;
    return m[3] != 0.0f || m[7] != 0.0f || m[11] != 0.0f || m[15] != 1.0f;
}
