/* SPDX-License-Identifier: MIT */
/*
 * light.c - the lighting state (GL 1.1 section 2.13;
 * docs/history/plans/opengl-plan.md 5.4, steps G12 and G21): glLight, glLightModel,
 * glMaterial, glColorMaterial and their queries, with the initial values
 * of tables 6.9 to 6.11. What a draw makes of them is ffmap.c's: the
 * generators' lights by type with OpenGL's rules (shader/frontend/keys.h
 * ff_gl_vertex), the light and material values as vertex constants.
 *
 * A light's position goes through the modelview matrix at the glLight
 * call and its spot direction through the matrix's upper-left 3x3
 * (2.13.2); both are kept, and answered by glGetLight, in eye
 * coordinates. Light and material colours are kept as given (GL 1.1
 * clamps only the lit colour). With GL_COLOR_MATERIAL on, the tracked
 * components follow the current colour (2.13.3): the draw reads the
 * vertex colour for them (ffmap.c), the state takes the current colour
 * when tracking starts and ends, at a glColorMaterial change and at
 * glGetMaterial (gl_light_track), and glMaterial leaves them alone, as
 * Mesa's _mesa_Materialfv does. Two-sided lighting is the vertex
 * program's second sum with the back material and the reversed normal
 * (ffmap.c, the key's FFVS_GLL_TWOSIDE); the hardware takes the back
 * colour for a back-facing polygon (draw.c). GL 1.2's
 * GL_LIGHT_MODEL_COLOR_CONTROL (2.13.1; GL_EXT_separate_specular_color's
 * number, gl_has_sepspec) chooses between GL 1.1's single colour and the
 * separate specular colour, which ffmap.c makes the vertex program's
 * COLOR1 (BCOLOR1) and the pixel program's colour sum after the texture
 * stages (3.9).
 */
#include "gl_int.h"

static void set4(GLfloat *d, GLfloat a, GLfloat b, GLfloat c, GLfloat e)
{
    d[0] = a;
    d[1] = b;
    d[2] = c;
    d[3] = e;
}

void gl_light_state_init(struct gl_state *s)
{
    u32 i;
    for (i = 0; i < GL_LIGHTS; i++) {                  /* table 6.10 */
        struct gl_light *l = &s->light[i];
        set4(l->ambient, 0.0f, 0.0f, 0.0f, 1.0f);
        if (i == 0) {
            set4(l->diffuse, 1.0f, 1.0f, 1.0f, 1.0f);
            set4(l->specular, 1.0f, 1.0f, 1.0f, 1.0f);
        } else {
            set4(l->diffuse, 0.0f, 0.0f, 0.0f, 1.0f);
            set4(l->specular, 0.0f, 0.0f, 0.0f, 1.0f);
        }
        set4(l->pos, 0.0f, 0.0f, 1.0f, 0.0f);
        l->dir[0] = l->dir[1] = 0.0f;
        l->dir[2] = -1.0f;
        l->exponent = 0.0f;
        l->cutoff = 180.0f;
        l->att[0] = 1.0f;
        l->att[1] = l->att[2] = 0.0f;
    }
    for (i = 0; i < 2; i++) {                          /* table 6.9 */
        struct gl_material *m = &s->mat[i];
        set4(m->ambient, 0.2f, 0.2f, 0.2f, 1.0f);
        set4(m->diffuse, 0.8f, 0.8f, 0.8f, 1.0f);
        set4(m->specular, 0.0f, 0.0f, 0.0f, 1.0f);
        set4(m->emission, 0.0f, 0.0f, 0.0f, 1.0f);
        m->shininess = 0.0f;
        m->index[0] = 0.0f;
        m->index[1] = m->index[2] = 1.0f;
    }
    set4(s->lm_ambient, 0.2f, 0.2f, 0.2f, 1.0f);
    s->lm_local = s->lm_two = GL_FALSE;
    s->cm_face = GL_FRONT_AND_BACK;
    s->cm_mode = GL_AMBIENT_AND_DIFFUSE;
}

/* ------------------------------------------------------------ the colour material */

#define TR_AMB  1u
#define TR_DIF  2u
#define TR_SPC  4u
#define TR_EMI  8u

/* the components of face f's material (0 front, 1 back) GL_COLOR_MATERIAL tracks now */
static u32 tracked(const struct gl_context *c, u32 f)
{
    if (!gl_on(c, GLC_COLOR_MATERIAL)) return 0;
    if ((f == 0 && c->st.cm_face == GL_BACK) || (f == 1 && c->st.cm_face == GL_FRONT)) return 0;
    switch (c->st.cm_mode) {
    case GL_AMBIENT: return TR_AMB;
    case GL_DIFFUSE: return TR_DIF;
    case GL_SPECULAR: return TR_SPC;
    case GL_EMISSION: return TR_EMI;
    default: return TR_AMB | TR_DIF;        /* GL_AMBIENT_AND_DIFFUSE */
    }
}

void gl_light_track(struct gl_context *c)
{
    u32 f;
    for (f = 0; f < 2; f++) {
        struct gl_material *m = &c->st.mat[f];
        u32 t = tracked(c, f);
        if (t & TR_AMB) memcpy(m->ambient, c->color, sizeof m->ambient);
        if (t & TR_DIF) memcpy(m->diffuse, c->color, sizeof m->diffuse);
        if (t & TR_SPC) memcpy(m->specular, c->color, sizeof m->specular);
        if (t & TR_EMI) memcpy(m->emission, c->color, sizeof m->emission);
    }
}

void gli_ColorMaterial(struct gl_context *c, GLenum face, GLenum mode)
{
    GL_OUTSIDE(c);
    if ((face != GL_FRONT && face != GL_BACK && face != GL_FRONT_AND_BACK) ||
        (mode != GL_EMISSION && mode != GL_AMBIENT && mode != GL_DIFFUSE && mode != GL_SPECULAR &&
         mode != GL_AMBIENT_AND_DIFFUSE)) {
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
    gl_light_track(c);                  /* what the old mode tracked keeps the colour */
    c->st.cm_face = face;
    c->st.cm_mode = mode;
    gl_light_track(c);
    c->dirty |= GL_D_PROG | GL_D_VSCONST;
}

/* ------------------------------------------------------------ lights */

/* the number of values a light parameter has, 0: none of them */
static u32 light_n(GLenum pname)
{
    switch (pname) {
    case GL_AMBIENT: case GL_DIFFUSE: case GL_SPECULAR: case GL_POSITION: return 4;
    case GL_SPOT_DIRECTION: return 3;
    case GL_SPOT_EXPONENT: case GL_SPOT_CUTOFF: case GL_CONSTANT_ATTENUATION: case GL_LINEAR_ATTENUATION:
    case GL_QUADRATIC_ATTENUATION:
        return 1;
    }
    return 0;
}

static struct gl_light *light_of(struct gl_context *c, GLenum li)
{
    if (li < GL_LIGHT0 || li >= GL_LIGHT0 + GL_LIGHTS) return NULL;
    return &c->st.light[li - GL_LIGHT0];
}

static void light(struct gl_context *c, GLenum li, GLenum pname, const GLfloat *v)
{
    struct gl_light *l;
    const GLfloat *m = c->mv[c->mv_n - 1].m;
    u32 r;
    GL_OUTSIDE(c);
    if (!(l = light_of(c, li)) || !light_n(pname)) {
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
    switch (pname) {
    case GL_AMBIENT: memcpy(l->ambient, v, 16); break;
    case GL_DIFFUSE: memcpy(l->diffuse, v, 16); break;
    case GL_SPECULAR: memcpy(l->specular, v, 16); c->dirty |= GL_D_PROG; break;   /* specular or none: the key */
    case GL_POSITION:                   /* P' = M P (2.13.2) */
        for (r = 0; r < 4; r++) l->pos[r] = m[r] * v[0] + m[4 + r] * v[1] + m[8 + r] * v[2] + m[12 + r] * v[3];
        c->dirty |= GL_D_PROG;          /* directional or not: the key */
        break;
    case GL_SPOT_DIRECTION:             /* the upper-left 3x3 of M */
        for (r = 0; r < 3; r++) l->dir[r] = m[r] * v[0] + m[4 + r] * v[1] + m[8 + r] * v[2];
        break;
    case GL_SPOT_EXPONENT:
        if (!(v[0] >= 0.0f && v[0] <= 128.0f)) {
            gl_error(c, GL_INVALID_VALUE);
            return;
        }
        l->exponent = v[0];
        break;
    case GL_SPOT_CUTOFF:
        if (!((v[0] >= 0.0f && v[0] <= 90.0f) || v[0] == 180.0f)) {
            gl_error(c, GL_INVALID_VALUE);
            return;
        }
        l->cutoff = v[0];
        c->dirty |= GL_D_PROG;          /* a spot light or not: the key */
        break;
    default:                            /* the attenuations */
        if (!(v[0] >= 0.0f)) {
            gl_error(c, GL_INVALID_VALUE);
            return;
        }
        l->att[pname - GL_CONSTANT_ATTENUATION] = v[0];
        break;
    }
    c->dirty |= GL_D_VSCONST;
}

void gli_Lightf(struct gl_context *c, GLenum li, GLenum pname, GLfloat param)
{
    GLfloat v[4];
    if (light_n(pname) > 1) {           /* a vector: the v forms only */
        GL_OUTSIDE(c);
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
    v[0] = param;
    v[1] = v[2] = v[3] = 0.0f;
    light(c, li, pname, v);
}

void gli_Lighti(struct gl_context *c, GLenum li, GLenum pname, GLint param)
{
    gli_Lightf(c, li, pname, (GLfloat)param);
}

void gli_Lightfv(struct gl_context *c, GLenum li, GLenum pname, const GLfloat *params)
{
    GLfloat v[4];
    u32 i, n = light_n(pname);
    if (!params) return;
    v[0] = v[1] = v[2] = v[3] = 0.0f;
    for (i = 0; i < n; i++) v[i] = params[i];
    light(c, li, pname, v);
}

/* integer colours onto [-1, 1] (table 2.6), the other values as they are (2.13.2) */
void gli_Lightiv(struct gl_context *c, GLenum li, GLenum pname, const GLint *params)
{
    GLfloat v[4];
    u32 i, n = light_n(pname);
    int colour = pname == GL_AMBIENT || pname == GL_DIFFUSE || pname == GL_SPECULAR;
    if (!params) return;
    v[0] = v[1] = v[2] = v[3] = 0.0f;
    for (i = 0; i < n; i++) v[i] = colour ? GL_NI(params[i]) : (GLfloat)params[i];
    light(c, li, pname, v);
}

/* the values of a light parameter; 0 (and the error) if it has none */
static u32 light_get(struct gl_context *c, GLenum li, GLenum pname, GLfloat *v)
{
    const struct gl_light *l;
    u32 n;
    if (c->in_begin) {
        gl_error(c, GL_INVALID_OPERATION);
        return 0;
    }
    if (!(l = light_of(c, li)) || !(n = light_n(pname))) {
        gl_error(c, GL_INVALID_ENUM);
        return 0;
    }
    switch (pname) {
    case GL_AMBIENT: memcpy(v, l->ambient, 16); break;
    case GL_DIFFUSE: memcpy(v, l->diffuse, 16); break;
    case GL_SPECULAR: memcpy(v, l->specular, 16); break;
    case GL_POSITION: memcpy(v, l->pos, 16); break;
    case GL_SPOT_DIRECTION: memcpy(v, l->dir, 12); break;
    case GL_SPOT_EXPONENT: v[0] = l->exponent; break;
    case GL_SPOT_CUTOFF: v[0] = l->cutoff; break;
    default: v[0] = l->att[pname - GL_CONSTANT_ATTENUATION]; break;
    }
    return n;
}

void gli_GetLightfv(struct gl_context *c, GLenum li, GLenum pname, GLfloat *params)
{
    GLfloat v[4];
    u32 i, n;
    if (!params || !(n = light_get(c, li, pname, v))) return;
    for (i = 0; i < n; i++) params[i] = v[i];
}

/* 6.1.3: colours mapped from [-1, 1] onto the integers, the rest rounded */
static GLint to_int(GLfloat f, int colour)
{
    GLdouble d = colour ? (GLdouble)f * 2147483647.0 : (GLdouble)f;
    if (d >= 2147483647.0) return 2147483647;
    if (d <= -2147483648.0) return (GLint)0x80000000u;
    return (GLint)(d < 0 ? d - 0.5 : d + 0.5);
}

void gli_GetLightiv(struct gl_context *c, GLenum li, GLenum pname, GLint *params)
{
    GLfloat v[4];
    u32 i, n;
    int colour = pname == GL_AMBIENT || pname == GL_DIFFUSE || pname == GL_SPECULAR;
    if (!params || !(n = light_get(c, li, pname, v))) return;
    for (i = 0; i < n; i++) params[i] = to_int(v[i], colour);
}

/* ------------------------------------------------------------ the light model */

static void light_model(struct gl_context *c, GLenum pname, const GLfloat *v)
{
    GL_OUTSIDE(c);
    switch (pname) {
    case GL_LIGHT_MODEL_AMBIENT:
        memcpy(c->st.lm_ambient, v, 16);
        c->dirty |= GL_D_VSCONST;
        return;
    case GL_LIGHT_MODEL_LOCAL_VIEWER:
        c->st.lm_local = v[0] != 0.0f ? GL_TRUE : GL_FALSE;
        c->dirty |= GL_D_PROG;
        return;
    case GL_LIGHT_MODEL_TWO_SIDE:
        c->st.lm_two = v[0] != 0.0f ? GL_TRUE : GL_FALSE;
        c->dirty |= GL_D_PROG;          /* the back colours or none: the key */
        return;
    case GL_LIGHT_MODEL_COLOR_CONTROL:
        /* GL 1.2 2.13.1 (GL_EXT_separate_specular_color's number): one of
         * the two names, compared as Mesa does (the float of the enum); any
         * other value is GL_INVALID_ENUM and changes nothing */
        if (!gl_has_sepspec()) break;
        if (v[0] != (GLfloat)GL_SINGLE_COLOR && v[0] != (GLfloat)GL_SEPARATE_SPECULAR_COLOR) break;
        c->st.light_color_control = v[0] == (GLfloat)GL_SINGLE_COLOR ? GL_SINGLE_COLOR : GL_SEPARATE_SPECULAR_COLOR;
        c->dirty |= GL_D_PROG;          /* the specular term in COLOR0 or in COLOR1 and the colour sum: the keys */
        return;
    }
    gl_error(c, GL_INVALID_ENUM);
}

void gli_LightModelf(struct gl_context *c, GLenum pname, GLfloat param)
{
    GLfloat v[4];
    if (pname == GL_LIGHT_MODEL_AMBIENT) {
        GL_OUTSIDE(c);
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
    v[0] = param;
    v[1] = v[2] = v[3] = 0.0f;
    light_model(c, pname, v);
}

void gli_LightModeli(struct gl_context *c, GLenum pname, GLint param)
{
    gli_LightModelf(c, pname, (GLfloat)param);
}

void gli_LightModelfv(struct gl_context *c, GLenum pname, const GLfloat *params)
{
    GLfloat v[4];
    if (!params) return;
    v[0] = params[0];
    v[1] = v[2] = v[3] = 0.0f;
    if (pname == GL_LIGHT_MODEL_AMBIENT) {
        v[1] = params[1];
        v[2] = params[2];
        v[3] = params[3];
    }
    light_model(c, pname, v);
}

void gli_LightModeliv(struct gl_context *c, GLenum pname, const GLint *params)
{
    GLfloat v[4];
    if (!params) return;
    if (pname == GL_LIGHT_MODEL_AMBIENT) {
        v[0] = GL_NI(params[0]);
        v[1] = GL_NI(params[1]);
        v[2] = GL_NI(params[2]);
        v[3] = GL_NI(params[3]);
    } else {
        v[0] = (GLfloat)params[0];
        v[1] = v[2] = v[3] = 0.0f;
    }
    light_model(c, pname, v);
}

/* ------------------------------------------------------------ materials */

static u32 material_n(GLenum pname)
{
    switch (pname) {
    case GL_AMBIENT: case GL_DIFFUSE: case GL_SPECULAR: case GL_EMISSION: case GL_AMBIENT_AND_DIFFUSE: return 4;
    case GL_COLOR_INDEXES: return 3;
    case GL_SHININESS: return 1;
    }
    return 0;
}

/* allowed between glBegin and glEnd (2.6.3); the primitive is drawn with
 * the values at its glEnd (logged once a context) */
static void material(struct gl_context *c, GLenum face, GLenum pname, const GLfloat *v)
{
    u32 f, f0, f1;
    if ((face != GL_FRONT && face != GL_BACK && face != GL_FRONT_AND_BACK) || !material_n(pname)) {
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
    if (pname == GL_SHININESS && !(v[0] >= 0.0f && v[0] <= 128.0f)) {
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    if (c->in_begin && !(c->logged & GL_LOG_MATBEGIN)) {
        c->logged |= GL_LOG_MATBEGIN;
        gl_log("glMaterial between glBegin and glEnd: the primitive is drawn with the values at glEnd");
    }
    f0 = face == GL_BACK ? 1 : 0;
    f1 = face == GL_FRONT ? 0 : 1;
    for (f = f0; f <= f1; f++) {
        struct gl_material *m = &c->st.mat[f];
        u32 t = tracked(c, f);
        switch (pname) {
        case GL_AMBIENT: if (!(t & TR_AMB)) memcpy(m->ambient, v, 16); break;
        case GL_DIFFUSE: if (!(t & TR_DIF)) memcpy(m->diffuse, v, 16); break;
        case GL_SPECULAR: if (!(t & TR_SPC)) memcpy(m->specular, v, 16); break;
        case GL_EMISSION: if (!(t & TR_EMI)) memcpy(m->emission, v, 16); break;
        case GL_AMBIENT_AND_DIFFUSE:
            if (!(t & TR_AMB)) memcpy(m->ambient, v, 16);
            if (!(t & TR_DIF)) memcpy(m->diffuse, v, 16);
            break;
        case GL_SHININESS: m->shininess = v[0]; break;
        default: memcpy(m->index, v, 12); break;
        }
    }
    c->dirty |= GL_D_VSCONST;
    if (pname == GL_SPECULAR) c->dirty |= GL_D_PROG;   /* specular or none: the key */
}

void gli_Materialf(struct gl_context *c, GLenum face, GLenum pname, GLfloat param)
{
    GLfloat v[4];
    if (pname != GL_SHININESS) {        /* the vectors: the v forms only */
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
    v[0] = param;
    v[1] = v[2] = v[3] = 0.0f;
    material(c, face, pname, v);
}

void gli_Materiali(struct gl_context *c, GLenum face, GLenum pname, GLint param)
{
    gli_Materialf(c, face, pname, (GLfloat)param);
}

void gli_Materialfv(struct gl_context *c, GLenum face, GLenum pname, const GLfloat *params)
{
    GLfloat v[4];
    u32 i, n = material_n(pname);
    if (!params) return;
    v[0] = v[1] = v[2] = v[3] = 0.0f;
    for (i = 0; i < n; i++) v[i] = params[i];
    material(c, face, pname, v);
}

void gli_Materialiv(struct gl_context *c, GLenum face, GLenum pname, const GLint *params)
{
    GLfloat v[4];
    u32 i, n = material_n(pname);
    int colour = n == 4;
    if (!params) return;
    v[0] = v[1] = v[2] = v[3] = 0.0f;
    for (i = 0; i < n; i++) v[i] = colour ? GL_NI(params[i]) : (GLfloat)params[i];
    material(c, face, pname, v);
}

static u32 material_get(struct gl_context *c, GLenum face, GLenum pname, GLfloat *v)
{
    const struct gl_material *m;
    if (c->in_begin) {
        gl_error(c, GL_INVALID_OPERATION);
        return 0;
    }
    if ((face != GL_FRONT && face != GL_BACK) || !material_n(pname) || pname == GL_AMBIENT_AND_DIFFUSE) {
        gl_error(c, GL_INVALID_ENUM);
        return 0;
    }
    gl_light_track(c);
    m = &c->st.mat[face == GL_BACK ? 1 : 0];
    switch (pname) {
    case GL_AMBIENT: memcpy(v, m->ambient, 16); return 4;
    case GL_DIFFUSE: memcpy(v, m->diffuse, 16); return 4;
    case GL_SPECULAR: memcpy(v, m->specular, 16); return 4;
    case GL_EMISSION: memcpy(v, m->emission, 16); return 4;
    case GL_SHININESS: v[0] = m->shininess; return 1;
    default: memcpy(v, m->index, 12); return 3;
    }
}

void gli_GetMaterialfv(struct gl_context *c, GLenum face, GLenum pname, GLfloat *params)
{
    GLfloat v[4];
    u32 i, n;
    if (!params || !(n = material_get(c, face, pname, v))) return;
    for (i = 0; i < n; i++) params[i] = v[i];
}

void gli_GetMaterialiv(struct gl_context *c, GLenum face, GLenum pname, GLint *params)
{
    GLfloat v[4];
    u32 i, n;
    if (!params || !(n = material_get(c, face, pname, v))) return;
    for (i = 0; i < n; i++) params[i] = to_int(v[i], n == 4);
}
