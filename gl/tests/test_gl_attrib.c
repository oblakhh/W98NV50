/* SPDX-License-Identifier: MIT */
/* test_gl_attrib.c - the attribute stacks (attrib.c, docs/history/plans/gl11-plan.md
 * WP2): every field of struct gl_state belongs to exactly one group (its
 * row in attrib.c's table, the rows covering the structure as the compiler
 * lays it out) and comes back from a pop of that group and of no other;
 * every enable belongs to GL_ENABLE_BIT and one other group; the current
 * values, the matrix mode, the texture units (bindings by name, the bound
 * objects' parameters, environments, the active unit) and the list base;
 * the stacks' depths, overflow, underflow and the glBegin errors; the
 * client stack; the dirty groups after a pop and what the channel gets
 * again; the colour material's tracking; gl_drv_copy (DrvCopyContext). */
#include "gltest.h"
#include "attrib.h"

#define X(name) ((gl_pfn_##name)gl_ext_table[GL_X_##name])
#define S3 NV50_SUBCH_3D
static u32 m3(u32 mthd) { return F.last[S3][mthd / 4]; }
static float f3(u32 mthd) { float f; u32 v = m3(mthd); memcpy(&f, &v, 4); return f; }

static void draw(void)
{
    G(Begin)(GL_POINTS);
    G(Vertex2f)(0.0f, 0.0f);
    G(End)();
    G(Flush)();
}

static int ones(u32 v)
{
    int n = 0;
    for (; v; v &= v - 1) n++;
    return n;
}

static u32 align_up(u32 v, u32 a)
{
    return (v + a - 1u) / a * a;
}

/* the table covers struct gl_state: in order, each row where the compiler
 * puts the member after the previous one (a member without a row moves
 * the next row's offset), the end at the structure's size. A member the
 * compiler fits into the padding before the next one (a GLboolean before
 * a GLenum) moves nothing and is not seen: fields() then finds it only if
 * it is a row */
static void layout(void)
{
    u32 i, end = 0, maxal = 1, words = 0;
    for (i = 0; i < gl_attrib_nfields; i++) {
        const struct gl_attrib_field *f = &gl_attrib_fields[i];
        CHECKF(f->off == align_up(end, f->align), "%s at %u, expected %u: a field without a row before it?", f->name,
               f->off, align_up(end, f->align));
        CHECKF(f->group == 0 || ones(f->group) == 1, "%s has groups 0x%x", f->name, f->group);
        if (f->group == 0) {
            words++;
            CHECKF(!strcmp(f->name, "en") || !strcmp(f->name, "unit_en") || !strcmp(f->name, "eval_en"),
                   "%s has no group", f->name);
        }
        end = f->off + f->size;
        if (f->align > maxal) maxal = f->align;
    }
    CHECKF(align_up(end, maxal) == sizeof(struct gl_state), "the rows end at %u of %u: a field without a row at the end?",
           end, (u32)sizeof(struct gl_state));
    CHECK(words == 3);
}

/* every enable: GL_ENABLE_BIT and exactly one other group */
static void cap_groups(void)
{
    int i;
    for (i = 0; i < GLC_END; i++) {
        u32 g = gl_attrib_cap_group(i);
        CHECKF(ones(g) == 1 && !(g & GL_ENABLE_BIT), "cap %d: group 0x%x", i, g);
    }
    CHECK(gl_attrib_cap_group(GLC_FOG) == GL_FOG_BIT);
    CHECK(gl_attrib_cap_group(GLC_TEXTURE_GEN_Q) == GL_TEXTURE_BIT);
    CHECK(gl_attrib_cap_group(GLC_CLIP_PLANE0 + 3) == GL_TRANSFORM_BIT);
    CHECK(gl_attrib_cap_group(GLC_LIGHT0 + 7) == GL_LIGHTING_BIT);
    CHECK(gl_attrib_cap_group(GLC_MAP2_VERTEX_4) == GL_EVAL_BIT);
    CHECK(gl_attrib_cap_group(GLC_SCISSOR_TEST) == GL_SCISSOR_BIT);
}

/* each field by its bytes: back after a pop of its group, left alone by a
 * pop of every other group */
static void fields(void)
{
    u32 i, k;
    u8 *st = (u8 *)&C->st;
    for (i = 0; i < gl_attrib_nfields; i++) {
        const struct gl_attrib_field *f = &gl_attrib_fields[i];
        int ok_back = 1, ok_kept = 1;
        if (!f->group) continue;
        gl_state_init(C);
        for (k = 0; k < f->size; k++) st[f->off + k] = (u8)(0x11 + k);
        G(PushAttrib)(f->group);
        for (k = 0; k < f->size; k++) st[f->off + k] = (u8)(0x80 + k);
        G(PopAttrib)();
        for (k = 0; k < f->size; k++) ok_back &= st[f->off + k] == (u8)(0x11 + k);
        CHECKF(ok_back, "%s not back after a pop of 0x%x", f->name, f->group);
        G(PushAttrib)(GL_ALL_ATTRIB_BITS & ~f->group);
        for (k = 0; k < f->size; k++) st[f->off + k] = (u8)(0x40 + k);
        G(PopAttrib)();
        for (k = 0; k < f->size; k++) ok_kept &= st[f->off + k] == (u8)(0x40 + k);
        CHECKF(ok_kept, "%s changed by a pop of the other groups", f->name);
        CHECK(G(GetError)() == GL_NO_ERROR);
    }
    gl_state_init(C);
}

/* GL 1.3's GL_MULTISAMPLE_BIT (table 6.13 "multisample"; X4: kept, no
 * effect): the four enables (GL_MULTISAMPLE initially on) and
 * glSampleCoverage's value (clamped to [0, 1], 4.1.3) and invert come
 * back from a pop of the group, the enables also from GL_ENABLE_BIT's,
 * and stay as set after a pop of every other group; nothing logs */
static void multisample(void)
{
    static const GLenum caps[4] = { GL_MULTISAMPLE, GL_SAMPLE_ALPHA_TO_COVERAGE, GL_SAMPLE_ALPHA_TO_ONE,
                                    GL_SAMPLE_COVERAGE };
    gl_pfn_SampleCoverage cov = (gl_pfn_SampleCoverage)gl_ext_table[GL_X_SampleCoverage];
    GLfloat f = -1.0f;
    GLboolean b = 7;
    u32 i, lines = F.lines;
    if (!gl_caps_core(13)) {            /* before GL 1.3: the enables are no enables */
        for (i = 0; i < 4; i++) CHECK(gl_cap_index(caps[i]) < 0);
        G(Enable)(GL_MULTISAMPLE);
        CHECK(G(GetError)() == GL_INVALID_ENUM);
        return;
    }
    CHECK(G(IsEnabled)(GL_MULTISAMPLE) == GL_TRUE && G(IsEnabled)(GL_SAMPLE_COVERAGE) == GL_FALSE);
    for (i = 0; i < 4; i++) CHECK(gl_attrib_cap_group(gl_cap_index(caps[i])) == GL_MULTISAMPLE_BIT);
    cov(0.25f, GL_TRUE);
    G(Enable)(GL_SAMPLE_ALPHA_TO_ONE);
    G(PushAttrib)(GL_MULTISAMPLE_BIT);
    cov(2.0f, GL_FALSE);
    G(GetFloatv)(GL_SAMPLE_COVERAGE_VALUE, &f);
    CHECK(f == 1.0f);                   /* clamped */
    cov(-3.0f, GL_FALSE);
    G(GetFloatv)(GL_SAMPLE_COVERAGE_VALUE, &f);
    CHECK(f == 0.0f);
    G(Disable)(GL_MULTISAMPLE);
    G(Disable)(GL_SAMPLE_ALPHA_TO_ONE);
    G(Enable)(GL_SAMPLE_COVERAGE);
    G(PopAttrib)();
    G(GetFloatv)(GL_SAMPLE_COVERAGE_VALUE, &f);
    G(GetBooleanv)(GL_SAMPLE_COVERAGE_INVERT, &b);
    CHECK(f == 0.25f && b == GL_TRUE);
    CHECK(G(IsEnabled)(GL_MULTISAMPLE) == GL_TRUE && G(IsEnabled)(GL_SAMPLE_ALPHA_TO_ONE) == GL_TRUE &&
          G(IsEnabled)(GL_SAMPLE_COVERAGE) == GL_FALSE);
    /* GL_ENABLE_BIT: the enables, not the coverage */
    G(PushAttrib)(GL_ENABLE_BIT);
    G(Disable)(GL_MULTISAMPLE);
    G(Enable)(GL_SAMPLE_ALPHA_TO_COVERAGE);
    cov(0.5f, GL_FALSE);
    G(PopAttrib)();
    G(GetFloatv)(GL_SAMPLE_COVERAGE_VALUE, &f);
    CHECK(G(IsEnabled)(GL_MULTISAMPLE) == GL_TRUE && G(IsEnabled)(GL_SAMPLE_ALPHA_TO_COVERAGE) == GL_FALSE && f == 0.5f);
    /* every other group: nothing of it */
    G(PushAttrib)(GL_ALL_ATTRIB_BITS & ~(GL_MULTISAMPLE_BIT | GL_ENABLE_BIT));
    cov(0.75f, GL_TRUE);
    G(Disable)(GL_MULTISAMPLE);
    G(PopAttrib)();
    G(GetFloatv)(GL_SAMPLE_COVERAGE_VALUE, &f);
    CHECK(G(IsEnabled)(GL_MULTISAMPLE) == GL_FALSE && f == 0.75f);
    /* GL_ALL_ATTRIB_BITS has the group */
    G(PushAttrib)(GL_ALL_ATTRIB_BITS);
    G(Enable)(GL_MULTISAMPLE);
    cov(0.125f, GL_FALSE);
    G(PopAttrib)();
    G(GetFloatv)(GL_SAMPLE_COVERAGE_VALUE, &f);
    G(GetBooleanv)(GL_SAMPLE_COVERAGE_INVERT, &b);
    CHECK(G(IsEnabled)(GL_MULTISAMPLE) == GL_FALSE && f == 0.75f && b == GL_TRUE);
    G(Enable)(GL_MULTISAMPLE);
    for (i = 1; i < 4; i++) G(Disable)(caps[i]);
    cov(1.0f, GL_FALSE);
    CHECK(G(GetError)() == GL_NO_ERROR && F.lines == lines);
    G(Begin)(GL_POINTS);
    cov(0.5f, GL_TRUE);
    G(End)();
    G(GetFloatv)(GL_SAMPLE_COVERAGE_VALUE, &f);
    CHECK(G(GetError)() == GL_INVALID_OPERATION && f == 1.0f);
}

/* each enable through glEnable/glIsEnabled: back after a pop of its group
 * and of GL_ENABLE_BIT, left by a pop of the others; the texture units'
 * enables on each unit */
static void enables(void)
{
    static const GLenum caps[] = {
        GL_ALPHA_TEST, GL_BLEND, GL_CULL_FACE, GL_DEPTH_TEST, GL_SCISSOR_TEST, GL_STENCIL_TEST,
        GL_POLYGON_OFFSET_FILL, GL_POLYGON_OFFSET_LINE, GL_POLYGON_OFFSET_POINT, GL_LINE_SMOOTH, GL_POINT_SMOOTH,
        GL_TEXTURE_2D, GL_CLIP_PLANE0, GL_CLIP_PLANE5, GL_FOG, GL_LIGHTING, GL_NORMALIZE, GL_COLOR_MATERIAL, GL_LIGHT0,
        GL_LIGHT7, GL_TEXTURE_GEN_S, GL_TEXTURE_GEN_Q, GL_LINE_STIPPLE, GL_POLYGON_STIPPLE, GL_POLYGON_SMOOTH,
        GL_COLOR_LOGIC_OP, GL_TEXTURE_1D, GL_AUTO_NORMAL, GL_INDEX_LOGIC_OP, GL_MAP1_COLOR_4, GL_MAP1_VERTEX_4,
        GL_MAP2_TEXTURE_COORD_2, GL_MAP2_VERTEX_4, GL_RESCALE_NORMAL_EXT, GL_TEXTURE_CUBE_MAP_ARB,
        GL_TEXTURE_3D };                /* GL 1.2's, here GL_EXT_texture3D's pending row */
    u32 i, u;
    for (i = 0; i < sizeof caps / sizeof caps[0]; i++) {
        int cap = gl_cap_index(caps[i]);
        u32 g = gl_attrib_cap_group(cap);
        CHECKF(cap >= 0, "0x%x", caps[i]);
        if (cap < 0) continue;
        for (u = 0; u < 2; u++) {
            G(Enable)(caps[i]);
            G(PushAttrib)(u ? GL_ENABLE_BIT : g);
            G(Disable)(caps[i]);
            G(PopAttrib)();
            CHECKF(G(IsEnabled)(caps[i]) == GL_TRUE, "0x%x not back after a pop of 0x%x", caps[i], u ? GL_ENABLE_BIT : g);
            G(PushAttrib)(GL_ALL_ATTRIB_BITS & ~(g | GL_ENABLE_BIT));
            G(Disable)(caps[i]);
            G(PopAttrib)();
            CHECKF(G(IsEnabled)(caps[i]) == GL_FALSE, "0x%x back after a pop of the other groups", caps[i]);
        }
    }
    /* each unit's own: unit 1's GL_TEXTURE_2D and generation come back
     * with GL_TEXTURE_BIT whatever unit is active at the pop */
    C->active_unit = 1;
    G(Enable)(GL_TEXTURE_2D);
    G(Enable)(GL_TEXTURE_GEN_T);
    C->active_unit = 0;
    G(PushAttrib)(GL_TEXTURE_BIT);
    C->active_unit = 1;
    G(Disable)(GL_TEXTURE_2D);
    G(Disable)(GL_TEXTURE_GEN_T);
    G(Enable)(GL_TEXTURE_GEN_S);
    G(PopAttrib)();
    CHECK(C->active_unit == 0);
    CHECK(gl_unit_on(C, 1, GLC_TEXTURE_2D) && gl_unit_on(C, 1, GLC_TEXTURE_GEN_T) && !gl_unit_on(C, 1, GLC_TEXTURE_GEN_S));
    CHECK(!gl_unit_on(C, 0, GLC_TEXTURE_2D));
    C->st.unit_en[1] = 0;
    CHECK(G(GetError)() == GL_NO_ERROR);
}

static void errors_and_depth(void)
{
    GLint v = -1;
    int i;
    G(GetIntegerv)(GL_ATTRIB_STACK_DEPTH, &v);
    CHECK(v == 0);
    G(GetIntegerv)(GL_MAX_ATTRIB_STACK_DEPTH, &v);
    CHECK(v == GL_ATTRIB_DEPTH);        /* caps.c limits[] (attrib/depth) */
    G(GetIntegerv)(GL_MAX_CLIENT_ATTRIB_STACK_DEPTH, &v);
    CHECK(v == GL_CATTRIB_DEPTH);
    CHECK(G(GetError)() == GL_NO_ERROR);
    G(PopAttrib)();
    CHECK(G(GetError)() == GL_STACK_UNDERFLOW);
    G(PopClientAttrib)();
    CHECK(G(GetError)() == GL_STACK_UNDERFLOW);
    for (i = 0; i < GL_ATTRIB_DEPTH; i++) {
        G(ClearStencil)(i);
        G(PushAttrib)(GL_STENCIL_BUFFER_BIT);
    }
    CHECK(G(GetError)() == GL_NO_ERROR);
    G(GetIntegerv)(GL_ATTRIB_STACK_DEPTH, &v);
    CHECK(v == GL_ATTRIB_DEPTH);
    G(ClearStencil)(99);
    G(PushAttrib)(GL_STENCIL_BUFFER_BIT);
    CHECK(G(GetError)() == GL_STACK_OVERFLOW);
    G(GetIntegerv)(GL_ATTRIB_STACK_DEPTH, &v);
    CHECK(v == GL_ATTRIB_DEPTH);
    for (i = GL_ATTRIB_DEPTH - 1; i >= 0; i--) {
        G(PopAttrib)();
        G(GetIntegerv)(GL_STENCIL_CLEAR_VALUE, &v);
        CHECKF(v == i, "level %d: %d", i, v);
    }
    CHECK(G(GetError)() == GL_NO_ERROR);
    /* between glBegin and glEnd: GL_INVALID_OPERATION, nothing pushed */
    G(Begin)(GL_POINTS);
    G(PushAttrib)(GL_ALL_ATTRIB_BITS);
    G(End)();
    CHECK(G(GetError)() == GL_INVALID_OPERATION);
    CHECK(C->attrib_n == 0);
    G(PushAttrib)(GL_CURRENT_BIT);
    G(Begin)(GL_POINTS);
    G(PopAttrib)();
    G(End)();
    CHECK(G(GetError)() == GL_INVALID_OPERATION);
    CHECK(C->attrib_n == 1);
    G(PopAttrib)();
    CHECK(G(GetError)() == GL_NO_ERROR);
    /* the client stack */
    for (i = 0; i < GL_CATTRIB_DEPTH; i++) G(PushClientAttrib)(GL_CLIENT_ALL_ATTRIB_BITS);
    G(GetIntegerv)(GL_CLIENT_ATTRIB_STACK_DEPTH, &v);
    CHECK(v == GL_CATTRIB_DEPTH && G(GetError)() == GL_NO_ERROR);
    G(PushClientAttrib)(GL_CLIENT_ALL_ATTRIB_BITS);
    CHECK(G(GetError)() == GL_STACK_OVERFLOW);
    for (i = 0; i < GL_CATTRIB_DEPTH; i++) G(PopClientAttrib)();
    G(GetIntegerv)(GL_CLIENT_ATTRIB_STACK_DEPTH, &v);
    CHECK(v == 0 && G(GetError)() == GL_NO_ERROR);
    /* bits GL 1.1 does not name are ignored */
    G(PushAttrib)(0x80000000u);
    G(PopAttrib)();
    CHECK(G(GetError)() == GL_NO_ERROR);
}

static void current(void)
{
    GLfloat fv[4];
    GLint iv[4];
    G(Color4f)(0.25f, 0.5f, 0.75f, 1.0f);
    G(TexCoord4f)(1.0f, 2.0f, 3.0f, 2.0f);          /* q != 1: the unit's q bit */
    G(Normal3f)(0.0f, 1.0f, 0.0f);
    C->index = 7.0f;
    C->edge = GL_FALSE;
    C->rpos.win[0] = 5.0f;
    C->rpos.valid = GL_FALSE;
    G(PushAttrib)(GL_CURRENT_BIT);
    G(Color4ub)(1, 2, 3, 4);
    G(TexCoord2f)(9.0f, 9.0f);
    G(Normal3f)(1.0f, 0.0f, 0.0f);
    C->index = 1.0f;
    C->edge = GL_TRUE;
    C->rpos.win[0] = 0.0f;
    C->rpos.valid = GL_TRUE;
    G(PopAttrib)();
    G(GetFloatv)(GL_CURRENT_COLOR, fv);
    CHECK(fv[0] == 0.25f && fv[1] == 0.5f && fv[2] == 0.75f && fv[3] == 1.0f);
    CHECK(C->color_ub[0] == gl_ubyte(0.25f) && C->color_ub[2] == gl_ubyte(0.75f) && C->color_ub[3] == 255);
    G(GetFloatv)(GL_CURRENT_TEXTURE_COORDS, fv);
    CHECK(fv[0] == 1.0f && fv[1] == 2.0f && fv[2] == 3.0f && fv[3] == 2.0f);
    CHECK(C->tc_qmask == 1 && C->tcv[0][0] == 1.0f && C->tcv[0][1] == 2.0f);
    G(GetIntegerv)(GL_CURRENT_NORMAL, iv);
    CHECK(iv[0] == 0 && iv[1] == 2147483647 && iv[2] == 0);
    CHECK(C->index == 7.0f && C->edge == GL_FALSE && C->rpos.win[0] == 5.0f && C->rpos.valid == GL_FALSE);
    /* another group's pop leaves them */
    G(PushAttrib)(GL_ALL_ATTRIB_BITS & ~GL_CURRENT_BIT);
    G(Color4f)(1.0f, 1.0f, 1.0f, 1.0f);
    G(TexCoord4f)(0.0f, 0.0f, 0.0f, 1.0f);
    G(PopAttrib)();
    CHECK(C->color[0] == 1.0f && C->color_ub[0] == 255 && C->tc_qmask == 0);
    C->index = 1.0f;
    C->edge = GL_TRUE;
    C->rpos.win[0] = 0.0f;
    C->rpos.valid = GL_TRUE;
    CHECK(G(GetError)() == GL_NO_ERROR);
}

static void transform_list(void)
{
    static const GLdouble plane[4] = { 1, 2, 3, 4 };
    GLdouble p[4];
    GLint v;
    G(MatrixMode)(GL_PROJECTION);
    G(ClipPlane)(GL_CLIP_PLANE2, plane);
    G(PushAttrib)(GL_TRANSFORM_BIT);
    G(MatrixMode)(GL_TEXTURE);
    G(Translatef)(5.0f, 0.0f, 0.0f);    /* the matrices are not the group's */
    G(MatrixMode)(GL_MODELVIEW);
    G(Translatef)(10.0f, 0.0f, 0.0f);
    {
        static const GLdouble other[4] = { 0, 0, 1, 0 };
        G(ClipPlane)(GL_CLIP_PLANE2, other);
    }
    G(PopAttrib)();
    G(GetIntegerv)(GL_MATRIX_MODE, &v);
    CHECK(v == GL_PROJECTION);
    G(GetClipPlane)(GL_CLIP_PLANE2, p);
    CHECK(p[0] == 1 && p[1] == 2 && p[2] == 3 && p[3] == 4);   /* eye coordinates as kept, not through the new modelview */
    CHECK(C->mv[C->mv_n - 1].m[12] == 10.0f && C->tex[0][C->tex_n[0] - 1].m[12] == 5.0f);
    G(MatrixMode)(GL_TEXTURE);
    G(LoadIdentity)();
    G(MatrixMode)(GL_MODELVIEW);
    G(LoadIdentity)();
    /* the list base */
    C->list.base = 100;
    G(PushAttrib)(GL_LIST_BIT);
    C->list.base = 5;
    G(PopAttrib)();
    CHECK(C->list.base == 100);
    G(PushAttrib)(GL_ALL_ATTRIB_BITS & ~GL_LIST_BIT);
    C->list.base = 0;
    G(PopAttrib)();
    CHECK(C->list.base == 0);
    CHECK(G(GetError)() == GL_NO_ERROR);
}

static void texture(void)
{
    GLuint names[3];
    GLint iv[4];
    GLfloat fv[4];
    u32 ntex = gl_scr.ntex;
    struct gl_texobj *t1;
    static const GLfloat red[4] = { 1, 0, 0, 1 };
    G(GenTextures)(3, names);
    G(BindTexture)(GL_TEXTURE_2D, names[0]);
    t1 = C->bound[0];
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_DECAL);
    G(TexGeni)(GL_S, GL_TEXTURE_GEN_MODE, GL_SPHERE_MAP);
    X(ActiveTextureARB)(GL_TEXTURE1_ARB);
    G(BindTexture)(GL_TEXTURE_2D, names[1]);
    G(TexEnvfv)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, red);
    X(ActiveTextureARB)(GL_TEXTURE0_ARB);
    G(PushAttrib)(GL_TEXTURE_BIT);
    /* change everything: bindings, the bound objects' parameters, environments, the active unit */
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    G(TexParameterfv)(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, red);
    G(BindTexture)(GL_TEXTURE_2D, names[2]);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);   /* not bound at the push: stays */
    G(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    G(TexGeni)(GL_S, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    X(ActiveTextureARB)(GL_TEXTURE1_ARB);
    G(BindTexture)(GL_TEXTURE_2D, 0);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_BLEND);
    C->dirty = 0;
    G(PopAttrib)();
    CHECK((C->dirty & (GL_D_TEX | GL_D_PROG | GL_D_PSCONST)) == (GL_D_TEX | GL_D_PROG | GL_D_PSCONST));
    CHECK(C->active_unit == 0);
    CHECK(C->bound[0] == t1 && C->bound[1]->name == names[1]);
    CHECK(t1->min_filter == GL_NEAREST && t1->wrap_s == GL_CLAMP && t1->border[0] == 0.0f);
    CHECK(C->env_mode[0] == GL_DECAL && C->env_mode[1] == GL_MODULATE && C->env_color[1][0] == 1.0f);
    CHECK(C->st.gen_mode[0][0] == GL_SPHERE_MAP);
    X(ActiveTextureARB)(GL_TEXTURE0_ARB);
    G(BindTexture)(GL_TEXTURE_2D, names[2]);
    G(GetTexParameteriv)(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, iv);
    CHECK(iv[0] == GL_NEAREST);
    G(BindTexture)(GL_TEXTURE_2D, names[0]);
    G(GetTexParameterfv)(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, fv);
    CHECK(fv[0] == 0.0f && fv[3] == 0.0f);
    /* GL 1.2's 3D binding and its texture's GL_TEXTURE_WRAP_R (GL_EXT_texture3D's pending row here) */
    {
        struct gl_texobj *t3;
        G(BindTexture)(GL_TEXTURE_3D, names[1]);
        CHECK(G(GetError)() == GL_INVALID_OPERATION);   /* a 2D texture's name */
        G(BindTexture)(GL_TEXTURE_3D, 40);
        t3 = C->bound_3d[0];
        G(TexParameteri)(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_CLAMP);
        G(PushAttrib)(GL_TEXTURE_BIT);
        G(TexParameteri)(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_REPEAT);
        G(BindTexture)(GL_TEXTURE_3D, 41);
        G(TexParameteri)(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);   /* not bound at the push: stays */
        G(PopAttrib)();
        CHECK(C->bound_3d[0] == t3 && t3->wrap_r == GL_CLAMP && G(GetError)() == GL_NO_ERROR);
        G(BindTexture)(GL_TEXTURE_3D, 41);
        CHECK(C->bound_3d[0]->wrap_r == GL_CLAMP_TO_EDGE);
        G(BindTexture)(GL_TEXTURE_3D, 0);
        {
            GLuint n3[2] = { 40, 41 };
            G(DeleteTextures)(2, n3);
        }
    }
    /* a name deleted since the push is bound anew, as an empty object */
    G(PushAttrib)(GL_TEXTURE_BIT);
    G(DeleteTextures)(1, &names[0]);
    CHECK(C->bound[0] == C->def && G(IsTexture)(names[0]) == GL_FALSE);
    G(PopAttrib)();
    CHECK(C->bound[0]->name == names[0] && C->bound[0] != C->def && G(IsTexture)(names[0]) == GL_TRUE);
    CHECK(C->bound[0]->min_filter == GL_NEAREST && C->bound[0]->wrap_s == GL_CLAMP);
    /* the default texture's parameters */
    G(BindTexture)(GL_TEXTURE_2D, 0);
    G(PushAttrib)(GL_TEXTURE_BIT);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
    G(PopAttrib)();
    CHECK(C->def->wrap_t == GL_REPEAT);
    /* a pop of the other groups leaves bindings and parameters */
    G(PushAttrib)(GL_ALL_ATTRIB_BITS & ~GL_TEXTURE_BIT);
    G(BindTexture)(GL_TEXTURE_2D, names[1]);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
    G(PopAttrib)();
    CHECK(C->bound[0]->name == names[1] && C->bound[0]->wrap_t == GL_CLAMP);
    CHECK(G(GetError)() == GL_NO_ERROR);
    /* the references: nothing kept alive once the names and the bindings go */
    G(BindTexture)(GL_TEXTURE_2D, 0);
    X(ActiveTextureARB)(GL_TEXTURE1_ARB);
    G(BindTexture)(GL_TEXTURE_2D, 0);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    {
        static const GLfloat zero[4] = { 0, 0, 0, 0 };
        G(TexEnvfv)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, zero);
    }
    X(ActiveTextureARB)(GL_TEXTURE0_ARB);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    G(DeleteTextures)(3, names);
    CHECK(gl_scr.ntex == ntex);
    gl_state_init(C);
    CHECK(G(GetError)() == GL_NO_ERROR);
}

/* GL_COLOR_MATERIAL on after a pop: the tracked material is the current colour */
static void color_material(void)
{
    GLfloat fv[4];
    G(Color4f)(1.0f, 0.0f, 0.0f, 1.0f);
    G(Enable)(GL_COLOR_MATERIAL);
    G(PushAttrib)(GL_LIGHTING_BIT);
    G(Color4f)(0.0f, 1.0f, 0.0f, 1.0f);
    G(Disable)(GL_COLOR_MATERIAL);       /* the material keeps green */
    G(PopAttrib)();
    CHECK(G(IsEnabled)(GL_COLOR_MATERIAL) == GL_TRUE);
    CHECK(C->st.mat[0].diffuse[1] == 1.0f && C->st.mat[0].diffuse[0] == 0.0f);
    G(GetMaterialfv)(GL_FRONT, GL_AMBIENT, fv);
    CHECK(fv[0] == 0.0f && fv[1] == 1.0f);
    /* going off with GL_ENABLE_BIT alone: the material keeps the colour it tracked */
    G(Disable)(GL_COLOR_MATERIAL);
    G(PushAttrib)(GL_ENABLE_BIT);
    G(Enable)(GL_COLOR_MATERIAL);
    G(Color4f)(0.0f, 0.0f, 1.0f, 1.0f);
    G(PopAttrib)();
    CHECK(G(IsEnabled)(GL_COLOR_MATERIAL) == GL_FALSE);
    CHECK(C->st.mat[0].diffuse[2] == 1.0f && C->st.mat[1].ambient[2] == 1.0f);
    gl_state_init(C);
    G(Color4f)(1.0f, 1.0f, 1.0f, 1.0f);
    CHECK(G(GetError)() == GL_NO_ERROR);
}

/* the hardware gets the popped state again: the methods after a draw
 * under the changed state and a pop are the ones before the change */
static void emitted(void)
{
    u32 vtx, vty, sch, dfunc, cull, bsrc, cmask, sref, psz;
    float lw;
    G(Viewport)(3, 4, 20, 10);
    G(Scissor)(1, 2, 30, 20);
    G(Enable)(GL_SCISSOR_TEST);
    G(DepthFunc)(GL_GEQUAL);
    G(Enable)(GL_DEPTH_TEST);
    G(Enable)(GL_CULL_FACE);
    G(CullFace)(GL_FRONT);
    G(BlendFunc)(GL_SRC_ALPHA, GL_ONE);
    G(ColorMask)(GL_TRUE, GL_FALSE, GL_TRUE, GL_FALSE);
    G(StencilFunc)(GL_EQUAL, 7, 0xff);
    G(LineWidth)(1.0f);
    draw();
    vtx = m3(NV50_3D_VIEWPORT_TRANSLATE_X(0));
    vty = m3(NV50_3D_VIEWPORT_TRANSLATE_Y(0));
    sch = m3(NV50_3D_SCISSOR_HORIZ(0));
    dfunc = m3(NV50_3D_DEPTH_TEST_FUNC);
    cull = m3(NV50_3D_CULL_FACE);
    bsrc = m3(NV50_3D_BLEND_FUNC_SRC_RGB);
    cmask = m3(NV50_3D_COLOR_MASK(0));
    sref = m3(NV50_3D_STENCIL_FRONT_FUNC_REF);
    psz = m3(NV50_3D_POINT_SIZE);
    lw = f3(NV50_3D_LINE_WIDTH);
    G(PushAttrib)(GL_ALL_ATTRIB_BITS);
    G(Viewport)(0, 0, 64, 48);
    G(Scissor)(0, 0, 64, 48);
    G(DepthFunc)(GL_LESS);
    G(CullFace)(GL_BACK);
    G(BlendFunc)(GL_ONE, GL_ZERO);
    G(ColorMask)(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    G(StencilFunc)(GL_ALWAYS, 0, 0xff);
    draw();
    CHECK(m3(NV50_3D_VIEWPORT_TRANSLATE_X(0)) != vtx && m3(NV50_3D_DEPTH_TEST_FUNC) != dfunc &&
          m3(NV50_3D_COLOR_MASK(0)) != cmask);
    G(PopAttrib)();
    draw();
    CHECK(m3(NV50_3D_VIEWPORT_TRANSLATE_X(0)) == vtx && m3(NV50_3D_VIEWPORT_TRANSLATE_Y(0)) == vty);
    CHECK(m3(NV50_3D_SCISSOR_HORIZ(0)) == sch);
    CHECK(m3(NV50_3D_DEPTH_TEST_FUNC) == dfunc && m3(NV50_3D_CULL_FACE) == cull);
    CHECK(m3(NV50_3D_BLEND_FUNC_SRC_RGB) == bsrc && m3(NV50_3D_COLOR_MASK(0)) == cmask);
    CHECK(m3(NV50_3D_STENCIL_FRONT_FUNC_REF) == sref && m3(NV50_3D_POINT_SIZE) == psz && f3(NV50_3D_LINE_WIDTH) == lw);
    /* each group marks what its setters mark */
    {
        static const struct { GLbitfield bit; u32 dirty; } t[] = {
            { GL_VIEWPORT_BIT, GL_D_VIEWPORT }, { GL_SCISSOR_BIT, GL_D_SCISSOR }, { GL_DEPTH_BUFFER_BIT, GL_D_ZSA },
            { GL_STENCIL_BUFFER_BIT, GL_D_ZSA }, { GL_COLOR_BUFFER_BIT, GL_D_BLEND | GL_D_ZSA | GL_D_PROG },
            { GL_POLYGON_BIT, GL_D_RAST }, { GL_LINE_BIT, GL_D_RAST }, { GL_POINT_BIT, GL_D_RAST },
            { GL_FOG_BIT, GL_D_PROG | GL_D_PSCONST }, { GL_LIGHTING_BIT, GL_D_PROG | GL_D_VSCONST | GL_D_RAST },
            { GL_TRANSFORM_BIT, GL_D_PROG | GL_D_VSCONST }, { GL_TEXTURE_BIT, GL_D_TEX | GL_D_PROG },
            { GL_ENABLE_BIT, GL_D_ZSA | GL_D_BLEND | GL_D_SCISSOR | GL_D_TEX | GL_D_RAST | GL_D_PROG } };
        u32 i;
        for (i = 0; i < sizeof t / sizeof t[0]; i++) {
            G(PushAttrib)(t[i].bit);
            C->dirty = 0;
            G(PopAttrib)();
            CHECKF((C->dirty & t[i].dirty) == t[i].dirty, "0x%x: dirty 0x%x", t[i].bit, C->dirty);
        }
    }
    G(Viewport)(0, 0, 64, 48);
    G(Scissor)(0, 0, 64, 48);
    gl_state_init(C);
    C->dirty = GL_D_ALL;
    CHECK(G(GetError)() == GL_NO_ERROR);
}

static void client(void)
{
    static GLfloat va[8], vb[8];
    GLint v;
    GLvoid *p;
    G(PixelStorei)(GL_PACK_ALIGNMENT, 1);
    G(PixelStorei)(GL_UNPACK_ALIGNMENT, 2);
    C->unpack.row_length = 17;          /* (pixel.c's glPixelStorei refuses it until WP3) */
    G(VertexPointer)(2, GL_FLOAT, 0, va);
    G(EnableClientState)(GL_VERTEX_ARRAY);
    X(ClientActiveTextureARB)(GL_TEXTURE1_ARB);
    G(TexCoordPointer)(2, GL_FLOAT, 8, va);
    G(EnableClientState)(GL_TEXTURE_COORD_ARRAY);
    X(LockArraysEXT)(0, 4);
    G(PushClientAttrib)(GL_CLIENT_ALL_ATTRIB_BITS);
    G(PixelStorei)(GL_PACK_ALIGNMENT, 8);
    G(PixelStorei)(GL_UNPACK_ALIGNMENT, 4);
    C->unpack.row_length = 0;
    X(UnlockArraysEXT)();
    G(VertexPointer)(3, GL_SHORT, 6, vb);
    G(DisableClientState)(GL_VERTEX_ARRAY);
    G(DisableClientState)(GL_TEXTURE_COORD_ARRAY);
    X(ClientActiveTextureARB)(GL_TEXTURE0_ARB);
    C->lk[GL_ARR_VERTEX].valid = 1;     /* a copy made under the new pointer */
    G(PopClientAttrib)();
    G(GetIntegerv)(GL_PACK_ALIGNMENT, &v);
    CHECK(v == 1);
    G(GetIntegerv)(GL_UNPACK_ALIGNMENT, &v);
    CHECK(v == 2 && C->unpack.row_length == 17);
    CHECK(G(IsEnabled)(GL_VERTEX_ARRAY) == GL_TRUE);
    G(GetIntegerv)(GL_VERTEX_ARRAY_SIZE, &v);
    CHECK(v == 2);
    G(GetIntegerv)(GL_VERTEX_ARRAY_TYPE, &v);
    CHECK(v == GL_FLOAT);
    G(GetPointerv)(GL_VERTEX_ARRAY_POINTER, &p);
    CHECK(p == (GLvoid *)va);
    CHECK(C->client_unit == 1 && G(IsEnabled)(GL_TEXTURE_COORD_ARRAY) == GL_TRUE);
    G(GetIntegerv)(GL_TEXTURE_COORD_ARRAY_STRIDE, &v);
    CHECK(v == 8);
    CHECK(C->locked == 1 && C->lock_first == 0 && C->lock_count == 4 && C->lk[GL_ARR_VERTEX].valid == 0);
    /* one bit at a time */
    G(PushClientAttrib)(GL_CLIENT_PIXEL_STORE_BIT);
    G(PixelStorei)(GL_PACK_ALIGNMENT, 4);
    G(DisableClientState)(GL_TEXTURE_COORD_ARRAY);
    G(PopClientAttrib)();
    G(GetIntegerv)(GL_PACK_ALIGNMENT, &v);
    CHECK(v == 1 && G(IsEnabled)(GL_TEXTURE_COORD_ARRAY) == GL_FALSE);
    G(PushClientAttrib)(GL_CLIENT_VERTEX_ARRAY_BIT);
    G(PixelStorei)(GL_PACK_ALIGNMENT, 4);
    G(EnableClientState)(GL_TEXTURE_COORD_ARRAY);
    G(PopClientAttrib)();
    G(GetIntegerv)(GL_PACK_ALIGNMENT, &v);
    CHECK(v == 4 && G(IsEnabled)(GL_TEXTURE_COORD_ARRAY) == GL_FALSE);
    /* inside glBegin/glEnd: client state, no error (as gl*Pointer) */
    G(Begin)(GL_POINTS);
    G(PushClientAttrib)(GL_CLIENT_PIXEL_STORE_BIT);
    G(PopClientAttrib)();
    G(End)();
    CHECK(G(GetError)() == GL_NO_ERROR);
    X(UnlockArraysEXT)();
    G(DisableClientState)(GL_TEXTURE_COORD_ARRAY);
    X(ClientActiveTextureARB)(GL_TEXTURE0_ARB);
    G(DisableClientState)(GL_VERTEX_ARRAY);
    G(PixelStorei)(GL_UNPACK_ALIGNMENT, 4);
    C->unpack.row_length = 0;
    CHECK(G(GetError)() == GL_NO_ERROR);
}

/* every group at once, nested pushes of different masks */
static void nested(void)
{
    GLint v;
    G(ClearStencil)(1);
    G(DepthFunc)(GL_EQUAL);
    G(PushAttrib)(GL_ALL_ATTRIB_BITS);
    G(ClearStencil)(2);
    G(DepthFunc)(GL_GREATER);
    G(PushAttrib)(GL_STENCIL_BUFFER_BIT);
    G(ClearStencil)(3);
    G(DepthFunc)(GL_NOTEQUAL);
    G(PopAttrib)();
    G(GetIntegerv)(GL_STENCIL_CLEAR_VALUE, &v);
    CHECK(v == 2);
    G(GetIntegerv)(GL_DEPTH_FUNC, &v);
    CHECK(v == GL_NOTEQUAL);
    G(PopAttrib)();
    G(GetIntegerv)(GL_STENCIL_CLEAR_VALUE, &v);
    CHECK(v == 1);
    G(GetIntegerv)(GL_DEPTH_FUNC, &v);
    CHECK(v == GL_EQUAL);
    gl_state_init(C);
    CHECK(G(GetError)() == GL_NO_ERROR);
}

/* NeHe lesson 43's FreeType text, call for call (FreeType.cpp make_dlist,
 * pushScreenCoordinateMatrix, print, pop_projection_matrix; Lesson43.cpp
 * DrawGLScene): the glPushAttrib(GL_TRANSFORM_BIT) around each
 * glMatrixMode keeps the mode, so the stacks balance frame after frame.
 * With glPushAttrib a stub (the build of the demos' first runs,
 * docs/software.md) the mode stayed GL_PROJECTION and the projection stack
 * underflowed, then overflowed. */
static void nehe43(void)
{
    GLuint base, tex = 0;
    GLint vp[4], v;
    GLfloat mv[16];
    static const GLubyte text[] = "Active FreeType Text";
    int frame, ch;
    G(Viewport)(0, 0, 64, 48);                  /* ReSizeGLScene */
    G(MatrixMode)(GL_PROJECTION);
    G(LoadIdentity)();
    G(Frustum)(-0.05, 0.05, -0.04, 0.04, 0.1, 100.0);
    G(MatrixMode)(GL_MODELVIEW);
    G(LoadIdentity)();
    G(GenTextures)(1, &tex);
    base = G(GenLists)(128);
    CHECK(base != 0);
    for (ch = 0; ch < 128; ch++) {
        G(NewList)(base + (GLuint)ch, GL_COMPILE);
        G(BindTexture)(GL_TEXTURE_2D, tex);
        G(PushMatrix)();
        G(Translatef)(1.0f, 0.0f, 0.0f);
        G(Translatef)(0.0f, -2.0f, 0.0f);
        G(Begin)(GL_QUADS);
        G(TexCoord2d)(0, 0); G(Vertex2f)(0, 10);
        G(TexCoord2d)(0, 1); G(Vertex2f)(0, 0);
        G(TexCoord2d)(1, 1); G(Vertex2f)(8, 0);
        G(TexCoord2d)(1, 0); G(Vertex2f)(8, 10);
        G(End)();
        G(PopMatrix)();
        G(Translatef)(9.0f, 0.0f, 0.0f);
        G(EndList)();
    }
    CHECK(G(GetError)() == GL_NO_ERROR);
    for (frame = 0; frame < 3; frame++) {
        G(Clear)(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        G(LoadIdentity)();
        G(Translatef)(0.0f, 0.0f, -1.0f);
        G(Color3ub)(0xff, 0, 0);
        G(PushMatrix)();
        G(LoadIdentity)();
        G(Rotatef)((GLfloat)frame, 0, 0, 1);
        G(Scalef)(1, 0.8f, 1);
        G(Translatef)(-180, 0, 0);
        /* print: pushScreenCoordinateMatrix */
        G(PushAttrib)(GL_TRANSFORM_BIT);
        G(GetIntegerv)(GL_VIEWPORT, vp);
        G(MatrixMode)(GL_PROJECTION);
        G(PushMatrix)();
        G(LoadIdentity)();
        G(Ortho)(vp[0], vp[2], vp[1], vp[3], -1.0, 1.0);       /* gluOrtho2D */
        G(PopAttrib)();
        G(PushAttrib)(GL_LIST_BIT | GL_CURRENT_BIT | GL_ENABLE_BIT | GL_TRANSFORM_BIT);
        G(MatrixMode)(GL_MODELVIEW);
        G(Disable)(GL_LIGHTING);
        G(Enable)(GL_TEXTURE_2D);
        G(Disable)(GL_DEPTH_TEST);
        G(Enable)(GL_BLEND);
        G(BlendFunc)(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        G(ListBase)(base);
        G(GetFloatv)(GL_MODELVIEW_MATRIX, mv);
        G(PushMatrix)();
        G(LoadIdentity)();
        G(Translatef)(320, 240, 0);
        G(MultMatrixf)(mv);
        G(CallLists)((GLsizei)(sizeof text - 1), GL_UNSIGNED_BYTE, text);
        G(PopMatrix)();
        G(PopAttrib)();
        /* pop_projection_matrix */
        G(PushAttrib)(GL_TRANSFORM_BIT);
        G(MatrixMode)(GL_PROJECTION);
        G(PopMatrix)();
        G(PopAttrib)();
        G(PopMatrix)();
        CHECKF(G(GetError)() == GL_NO_ERROR, "frame %d: %s", frame, F.last_line);
        G(GetIntegerv)(GL_MATRIX_MODE, &v);
        CHECK(v == GL_MODELVIEW);
        G(GetIntegerv)(GL_MODELVIEW_STACK_DEPTH, &v);
        CHECK(v == 1);
        G(GetIntegerv)(GL_PROJECTION_STACK_DEPTH, &v);
        CHECK(v == 1);
        G(GetIntegerv)(GL_ATTRIB_STACK_DEPTH, &v);
        CHECK(v == 0);
    }
    G(DeleteLists)(base, 128);
    G(DeleteTextures)(1, &tex);
    G(Disable)(GL_TEXTURE_2D);
    G(Disable)(GL_BLEND);
    G(Enable)(GL_DEPTH_TEST);
    gl_state_init(C);
    CHECK(G(GetError)() == GL_NO_ERROR);
}

/* gl_drv_copy: the groups of the mask from one context into another */
static void copy(void)
{
    struct gl_context *b = gl_drv_context_create();
    GLuint name;
    u32 lines;
    CHECK(b != NULL);
    if (!b) return;
    CHECK(gl_drv_share(C, b) == 0);
    G(GenTextures)(1, &name);
    G(BindTexture)(GL_TEXTURE_2D, name);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    G(DepthFunc)(GL_GEQUAL);
    G(ClearStencil)(5);
    G(Color4f)(0.5f, 0.5f, 0.5f, 1.0f);
    G(Enable)(GL_FOG);
    lines = F.lines;
    CHECK(gl_drv_copy(C, b, GL_DEPTH_BUFFER_BIT | GL_TEXTURE_BIT | GL_CURRENT_BIT) == 0);
    CHECK(F.lines == lines + 1 && strstr(F.last_line, "DrvCopyContext"));
    CHECK(b->st.depth_func == GL_GEQUAL && b->st.clear_stencil == 0 && b->color[0] == 0.5f);
    CHECK(!gl_on(b, GLC_FOG));
    CHECK(b->bound[0] == C->bound[0]);  /* shared names: the same object */
    CHECK(gl_drv_copy(C, b, GL_ALL_ATTRIB_BITS) == 0 && F.lines == lines + 1);   /* logged once */
    CHECK(b->st.clear_stencil == 5 && gl_on(b, GLC_FOG));
    CHECK(gl_drv_copy(C, C, GL_ALL_ATTRIB_BITS) == 0);
    CHECK(gl_drv_copy(NULL, b, GL_ALL_ATTRIB_BITS) != 0);
    b->in_begin = 1;
    CHECK(gl_drv_copy(C, b, GL_ALL_ATTRIB_BITS) != 0);
    b->in_begin = 0;
    CHECK(G(GetError)() == GL_NO_ERROR && b->error == GL_NO_ERROR);
    gl_drv_context_destroy(b);
    G(BindTexture)(GL_TEXTURE_2D, 0);
    G(DeleteTextures)(1, &name);
    gl_state_init(C);
    G(Color4f)(1.0f, 1.0f, 1.0f, 1.0f);
}

int main(void)
{
    GLint v = 0;
    layout();
    cap_groups();
    setup_opts = GL_OPT_EXT_TEST;       /* the extensions' entries, as gl-gpu runs it */
    CHECK(setup(64, 48, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    fields();
    enables();
    multisample();
    errors_and_depth();
    current();
    transform_list();
    texture();
    color_material();
    emitted();
    client();
    nested();
    nehe43();
    copy();
    /* a context destroyed with entries on its stacks frees them */
    G(PushAttrib)(GL_ALL_ATTRIB_BITS);
    G(PushClientAttrib)(GL_CLIENT_ALL_ATTRIB_BITS);
    G(GetIntegerv)(GL_ATTRIB_STACK_DEPTH, &v);
    CHECK(v == 1 && G(GetError)() == GL_NO_ERROR);
    teardown();
    /* without GL_OPT_EXT_TEST the depth limits wait for their scenes (rule 1) */
    setup_opts = 0;
    CHECK(setup(16, 16, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    G(GetIntegerv)(GL_MAX_ATTRIB_STACK_DEPTH, &v);
    G(GetError)();
    G(PushAttrib)(GL_ALL_ATTRIB_BITS);
    G(PopAttrib)();
    CHECK(G(GetError)() == GL_NO_ERROR);
    teardown();
    return done("test_gl_attrib");
}
