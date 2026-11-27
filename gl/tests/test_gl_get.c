/* SPDX-License-Identifier: MIT */
/*
 * test_gl_get.c - glGet and glIsEnabled of every GL 1.1 name
 * (docs/history/plans/gl11-plan.md WP9): the table gettab.h walked on a new
 * context, each name through glGetDoublev, glGetFloatv, glGetIntegerv and
 * glGetBooleanv (its count exactly, its initial value, the conversions of
 * 6.1.2), every enable also through glIsEnabled, glEnable and glDisable;
 * a scan of every enum value for names gl/ answers beyond the table; then
 * the walk and the scan once more as the guest has it (no
 * GL_OPT_EXT_TEST: a later version's or a pending row's name unanswered);
 * then the exceptions' behaviour: colour index (E1) and the accumulation
 * buffer (E2). The rows are GL 1.1's and those of 1.2, 1.3 and 1.4 by
 * their versions and extension rows (gettab.h).
 *
 * The names of the packages not merged yet (gettab.h GT_OPEN_OWNERS) may
 * be unanswered: counted and printed as handed over to their package.
 */
#include "gltest.h"
#include "gettab.h"

#define W 16
#define H 16
#define SENT_D (-12345.678)
#define SENT_F (-4321.5f)
#define SENT_I 0x5a5a5a5a
#define SENT_B 0xa5

static unsigned handed[GO_COUNT];

static void clear_errors(void)
{
    while (G(GetError)() != GL_NO_ERROR) { }
}

/* what gl/ answers for a row whose value depends on the drawable or on gl/ */
static void expected(const struct gt_row *r, double *x)
{
    u32 i;
    const struct gl_limit *l;
    for (i = 0; i < 16; i++) x[i] = i < 4 ? r->v[i] : 0.0;
    if (r->type == GT_X)
        for (i = 0; i < 16; i++) x[i] = (i % 5) == 0 ? 1.0 : 0.0;
    if (r->flags & GT_ONES) x[0] = 4294967295.0;
    if (r->owner == GO_CAPS && (l = gl_caps_limit(r->pname)) != NULL) {
        x[0] = l->v[0];
        x[1] = l->v[1];
    }
    if (r->pname == GL_AUX_BUFFERS) x[0] = 0.0;
    if (r->pname == GL_NUM_COMPRESSED_TEXTURE_FORMATS) x[0] = gl_has_s3tc() ? 3.0 : 0.0;
    if (r->pname == GL_COMPRESSED_TEXTURE_FORMATS) {    /* the rows of texcomp.c for general use, in its order */
        x[0] = GL_COMPRESSED_RGB_S3TC_DXT1_EXT;
        x[1] = GL_COMPRESSED_RGBA_S3TC_DXT3_EXT;
        x[2] = GL_COMPRESSED_RGBA_S3TC_DXT5_EXT;
    }
    if (!(r->flags & GT_DRAW)) return;
    switch (r->pname) {
    case GL_VIEWPORT: case GL_SCISSOR_BOX: x[0] = x[1] = 0; x[2] = W; x[3] = H; break;
    case GL_RED_BITS: case GL_GREEN_BITS: case GL_BLUE_BITS: case GL_ALPHA_BITS: x[0] = 8; break;
    case GL_DEPTH_BITS: x[0] = 24; break;
    case GL_STENCIL_BITS: x[0] = 8; break;
    default: break;                 /* the buffers (back, double-buffered), the accumulation bits (0): as v */
    }
}

static GLint want_int(const struct gt_row *r, double d)
{
    switch (r->type) {
    case GT_M: return (GLint)(GLuint)d;
    case GT_C: {
        double v;
        if (d == 0.0) return 0;
        v = (4294967295.0 * d - 1.0) / 2.0;   /* table 2.6's INT row inverted */
        v = v < 0 ? v - 0.5 : v + 0.5;
        if (v >= 2147483647.0) return 2147483647;
        if (v <= -2147483648.0) return (GLint)0x80000000u;
        return (GLint)v;
    }
    case GT_F: case GT_X: return (GLint)(d < 0 ? d - 0.5 : d + 0.5);
    default: return (GLint)d;
    }
}

static int close_to(double a, double b)
{
    double e = a - b, m = b < 0 ? -b : b;
    if (e < 0) e = -e;
    return e <= 1e-6 * (m > 1.0 ? m : 1.0);
}

/* the four queries of one name agree with gettab.h's row and with each
 * other (6.1.2); x: what the value must be, NULL: any (only agreement) */
static void judge(const struct gt_row *r, const double *x, const char *when)
{
    GLdouble d[20];
    GLfloat f[20];
    GLint iv[20];
    GLboolean b[20];
    u32 k, n = r->n, lines = F.lines;
    for (k = 0; k < 20; k++) { d[k] = SENT_D; f[k] = SENT_F; iv[k] = SENT_I; b[k] = SENT_B; }
    G(GetDoublev)(r->pname, d);
    G(GetFloatv)(r->pname, f);
    G(GetIntegerv)(r->pname, iv);
    G(GetBooleanv)(r->pname, b);
    CHECKF(G(GetError)() == GL_NO_ERROR, "%s (%s): an error", r->name, when);
    CHECKF(F.lines == lines, "%s (%s): logged \"%s\"", r->name, when, F.last_line);
    for (k = n; k < 20; k++)
        CHECKF(d[k] == SENT_D && f[k] == SENT_F && iv[k] == SENT_I && b[k] == SENT_B,
               "%s (%s): value %u written beyond its %u", r->name, when, k, n);
    for (k = 0; k < n; k++) {
        if (x) CHECKF(close_to(d[k], x[k]), "%s[%u] (%s): %g, want %g", r->name, k, when, d[k], x[k]);
        CHECKF(f[k] == (GLfloat)d[k], "%s[%u] (%s): float %g, double %g", r->name, k, when, f[k], d[k]);
        if (r->type == GT_C) {
            GLint w = want_int(r, d[k]);
            CHECKF(iv[k] - w <= 1 && w - iv[k] <= 1, "%s[%u] (%s): int %d, want %d", r->name, k, when, iv[k], w);
        } else {
            CHECKF(iv[k] == want_int(r, d[k]), "%s[%u] (%s): int %d, want %d", r->name, k, when, iv[k],
                   want_int(r, d[k]));
        }
        CHECKF(b[k] == (d[k] != 0.0 ? GL_TRUE : GL_FALSE), "%s[%u] (%s): boolean %u of %g", r->name, k, when, b[k],
               d[k]);
        if (r->type == GT_B || (r->flags & GT_CAP)) CHECKF(d[k] == 0.0 || d[k] == 1.0, "%s: not a boolean", r->name);
    }
    if (r->flags & GT_CAP) {
        GLboolean on = G(IsEnabled)(r->pname);
        CHECKF(G(GetError)() == GL_NO_ERROR && on == (d[0] != 0.0 ? GL_TRUE : GL_FALSE), "glIsEnabled(%s) (%s): %u",
               r->name, when, on);
    }
}

static int client_cap(GLenum p)
{
    return p == GL_VERTEX_ARRAY || p == GL_NORMAL_ARRAY || p == GL_COLOR_ARRAY || p == GL_INDEX_ARRAY ||
           p == GL_TEXTURE_COORD_ARRAY || p == GL_EDGE_FLAG_ARRAY || p == GL_SECONDARY_COLOR_ARRAY ||
           p == GL_FOG_COORDINATE_ARRAY;
}

static void set_cap(GLenum p, int on)
{
    if (client_cap(p)) {
        if (on) G(EnableClientState)(p);
        else G(DisableClientState)(p);
    } else {
        if (on) G(Enable)(p);
        else G(Disable)(p);
    }
}

/* a row's name is in force: its version, or the extension row that also
 * brings it (gettab.h GT_ROWEXT) */
static int row_in_force(const struct gt_row *r)
{
    return gl_caps_core(r->ver) || (r->ext && gl_caps_has_ext(r->ext));
}

/* the names of gettab.h on a new context */
static void walk(void)
{
    u32 i, k, answered = 0, caps = 0, later = 0;
    for (i = 0; i < GT_ROWS; i++) {
        const struct gt_row *r = &gt_rows[i];
        struct gt_row cf;
        GLdouble d[20];
        double x[16];
        if (!row_in_force(r)) {         /* a later version's name: scan() expects no answer */
            later++;
            continue;
        }
        /* GL_COMPRESSED_TEXTURE_FORMATS: as many values as
         * GL_NUM_COMPRESSED_TEXTURE_FORMATS (gettab.h): S3TC's three for
         * general use while GL_EXT_texture_compression_s3tc is in force
         * (texcomp.c; under GL_OPT_EXT_TEST pending), none before */
        if (r->pname == GL_COMPRESSED_TEXTURE_FORMATS) {
            cf = *r;
            cf.n = (unsigned char)(gl_has_s3tc() ? 3 : 0);
            r = &cf;
        }
        for (k = 0; k < 20; k++) d[k] = SENT_D;
        clear_errors();
        G(GetDoublev)(r->pname, d);
        if (G(GetError)() == GL_INVALID_ENUM && ((GT_OPEN_OWNERS >> r->owner) & 1)) {
            GLint iv = SENT_I;
            handed[r->owner]++;
            CHECKF(d[0] == SENT_D, "%s: unanswered, yet written", r->name);
            G(GetIntegerv)(r->pname, &iv);
            CHECKF(G(GetError)() == GL_INVALID_ENUM && iv == SENT_I, "%s: unanswered by glGetDoublev only", r->name);
            continue;
        }
        answered++;
        expected(r, x);
        if (r->flags & GT_MIN)
            for (k = 0; k < r->n; k++) CHECKF(d[k] >= r->v[k], "%s: %g below GL 1.1's %g", r->name, d[k], r->v[k]);
        if (r->flags & GT_RANGE) CHECKF(d[0] <= r->v[0] && d[1] >= r->v[1] && d[0] > 0, "%s: %g..%g", r->name, d[0], d[1]);
        if (r->flags & GT_GRAN) CHECKF(d[0] >= 0, "%s: %g", r->name, d[0]);
        judge(r, x, "initial");
        if (r->flags & GT_CAP) {        /* the other way and back */
            caps++;
            x[0] = 1.0 - r->v[0];
            set_cap(r->pname, x[0] != 0.0);
            CHECKF(G(GetError)() == GL_NO_ERROR, "gl%s(%s)", x[0] != 0.0 ? "Enable" : "Disable", r->name);
            judge(r, x, "toggled");
            set_cap(r->pname, r->v[0] != 0.0);
            x[0] = r->v[0];
            judge(r, x, "restored");
        } else {
            CHECKF(G(IsEnabled)(r->pname) == GL_FALSE && G(GetError)() == GL_INVALID_ENUM, "glIsEnabled(%s): not an enable",
                   r->name);
        }
    }
    printf("test_gl_get: %u names up to GL %d.%d (%u enables), %u answered; %u of a later version\n",
           (unsigned)GT_ROWS - later, gl_drv_core() / 10, gl_drv_core() % 10, caps, answered, later);
    for (i = 0; i < GO_COUNT; i++)
        if (handed[i]) printf("test_gl_get:   %u not answered yet: %s\n", handed[i], gt_owner_name[i]);
}

/* every value gl/ answers is in gettab.h, up to the version in force, or
 * an extension's (caps.c); the scan covers GL 1.1's ranges and the
 * extensions' */
static int in_table(GLenum p)
{
    u32 i;
    if (p == GL_LOGIC_OP) return 1;     /* GL_INDEX_LOGIC_OP's value */
    for (i = 0; i < GT_ROWS; i++)
        if (gt_rows[i].pname == p && row_in_force(&gt_rows[i])) return 1;
    return 0;
}

static void scan(void)
{
    static const GLenum ext[] = {
        GL_ACTIVE_TEXTURE_ARB, GL_CLIENT_ACTIVE_TEXTURE_ARB, GL_MAX_TEXTURE_UNITS_ARB, GL_FOG_DISTANCE_MODE_NV,
        GL_ARRAY_ELEMENT_LOCK_FIRST_EXT, GL_ARRAY_ELEMENT_LOCK_COUNT_EXT, GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT,
        GL_TEXTURE_BINDING_CUBE_MAP_ARB, GL_MAX_CUBE_MAP_TEXTURE_SIZE_ARB,
        GL_TEXTURE_CUBE_MAP_ARB, GL_RESCALE_NORMAL_EXT,
    };
    /* GL_EXT_texture3D's names are GL 1.2's (its row, pending or reported) */
    static const GLenum ext3d[] = {
        GL_TEXTURE_3D, GL_TEXTURE_BINDING_3D, GL_MAX_3D_TEXTURE_SIZE, GL_PACK_SKIP_IMAGES, GL_PACK_IMAGE_HEIGHT,
        GL_UNPACK_SKIP_IMAGES, GL_UNPACK_IMAGE_HEIGHT,
    };
    int has3d = gl_caps_has_ext("GL_EXT_texture3D");
    u32 p, k, extra = 0;
    for (p = 0; p < 0x10000u; p++) {
        GLdouble d[20];
        int known = in_table(p);
        for (k = 0; k < sizeof ext / sizeof ext[0]; k++)
            if (ext[k] == p) known = 1;
        for (k = 0; has3d && k < sizeof ext3d / sizeof ext3d[0]; k++)
            if (ext3d[k] == p) known = 1;
        /* GL_EXT_separate_specular_color's name is GL 1.2's */
        if (p == GL_LIGHT_MODEL_COLOR_CONTROL && gl_caps_has_ext("GL_EXT_separate_specular_color")) known = 1;
        d[0] = SENT_D;
        G(GetDoublev)(p, d);
        if (G(GetError)() == GL_NO_ERROR && !known) {
            extra++;
            CHECKF(0, "glGet answers 0x%x, which gettab.h does not list", p);
        }
        (void)G(IsEnabled)(p);
        if (G(GetError)() == GL_NO_ERROR && !known) {
            extra++;
            CHECKF(0, "glIsEnabled answers 0x%x, which gettab.h does not list", p);
        }
    }
    printf("test_gl_get: enum values 0 .. 0xffff scanned, %u answered outside the table and the extensions\n", extra);
}

/* errors: an unknown name, inside glBegin/glEnd */
static void errors(void)
{
    GLint iv[4] = { SENT_I, SENT_I, SENT_I, SENT_I };
    GLboolean b = SENT_B;
    clear_errors();
    G(GetIntegerv)(0x1234, iv);
    CHECK(G(GetError)() == GL_INVALID_ENUM && iv[0] == SENT_I);
    G(GetBooleanv)(GL_ACCUM, &b);       /* an enum, not a name of state */
    CHECK(G(GetError)() == GL_INVALID_ENUM && b == SENT_B);
    CHECK(G(IsEnabled)(0x1234) == GL_FALSE && G(GetError)() == GL_INVALID_ENUM);
    G(Begin)(GL_POINTS);
    G(GetIntegerv)(GL_VIEWPORT, iv);
    CHECK(iv[0] == SENT_I);
    CHECK(G(IsEnabled)(GL_FOG) == GL_FALSE);
    G(End)();
    CHECK(G(GetError)() == GL_INVALID_OPERATION && G(GetError)() == GL_NO_ERROR);
}

static const struct gt_row *row(GLenum p)
{
    u32 i;
    for (i = 0; i < GT_ROWS; i++)
        if (gt_rows[i].pname == p) return &gt_rows[i];
    return NULL;
}

static void judge4(GLenum p, double a, double b, double c, double d, const char *when)
{
    double x[16];
    memset(x, 0, sizeof x);
    x[0] = a; x[1] = b; x[2] = c; x[3] = d;
    judge(row(p), x, when);
}

/* conversions of values set (6.1.2): rounding, the colour mapping, booleans */
static void conversions(void)
{
    GLint iv[4];
    clear_errors();
    G(DepthRange)(0.25, 0.75);
    judge4(GL_DEPTH_RANGE, 0.25, 0.75, 0, 0, "glDepthRange(0.25, 0.75)");
    G(GetIntegerv)(GL_DEPTH_RANGE, iv);
    CHECK(iv[0] == 536870911 && iv[1] == 1610612735);
    G(DepthRange)(0.0, 1.0);
    G(Color4f)(1.0f, -1.0f, 0.5f, 0.0f);
    G(GetIntegerv)(GL_CURRENT_COLOR, iv);
    CHECK(iv[0] == 2147483647 && iv[1] == (GLint)0x80000000u && iv[2] == 1073741823 && iv[3] == 0);
    judge4(GL_CURRENT_COLOR, 1, -1, 0.5, 0, "glColor4f(1, -1, 0.5, 0)");
    G(Color4f)(1.0f, 1.0f, 1.0f, 1.0f);
    G(Fogf)(GL_FOG_DENSITY, 2.4f);
    G(GetIntegerv)(GL_FOG_DENSITY, iv);
    CHECK(iv[0] == 2);
    G(Fogf)(GL_FOG_DENSITY, 2.6f);
    G(GetIntegerv)(GL_FOG_DENSITY, iv);
    CHECK(iv[0] == 3);
    G(Fogf)(GL_FOG_DENSITY, 1.0f);
    G(PolygonOffset)(-1.6f, 0.4f);
    G(GetIntegerv)(GL_POLYGON_OFFSET_FACTOR, &iv[0]);
    G(GetIntegerv)(GL_POLYGON_OFFSET_UNITS, &iv[1]);
    CHECK(iv[0] == -2 && iv[1] == 0);
    judge4(GL_POLYGON_OFFSET_UNITS, 0.4, 0, 0, 0, "glPolygonOffset(-1.6, 0.4)");
    G(PolygonOffset)(0.0f, 0.0f);
    G(StencilMask)(0x0fu);
    judge4(GL_STENCIL_WRITEMASK, 15, 0, 0, 0, "glStencilMask(15)");
    G(StencilMask)(~0u);
    CHECK(G(GetError)() == GL_NO_ERROR);
}

/* E1: every index call keeps its state, answers it, draws nothing with it
 * and neither fails nor logs */
static void colour_index(void)
{
    static const GLshort idx[4] = { 1, 2, 3, 4 };
    static const GLfloat pos[8] = { 0, 0, 4, 0, 4, 4, 0, 4 };
    const GLdouble dv = 7.5;
    const GLfloat fv = -2.25f;
    const GLint iv1 = 9;
    const GLshort sv = -11;
    const GLubyte ubv = 250;
    GLvoid *ptr = NULL;
    GLint v;
    u32 lines;
    clear_errors();
    lines = F.lines;
    G(Indexf)(2.6f);
    judge4(GL_CURRENT_INDEX, 2.6f, 0, 0, 0, "glIndexf(2.6)");
    G(GetIntegerv)(GL_CURRENT_INDEX, &v);
    CHECK(v == 3);
    G(Indexi)(0);
    judge4(GL_CURRENT_INDEX, 0, 0, 0, 0, "glIndexi(0)");
    G(Indexub)(200);
    judge4(GL_CURRENT_INDEX, 200, 0, 0, 0, "glIndexub(200)");
    G(Indexs)(-3);
    judge4(GL_CURRENT_INDEX, -3, 0, 0, 0, "glIndexs(-3)");
    G(Indexd)(1.25);
    judge4(GL_CURRENT_INDEX, 1.25, 0, 0, 0, "glIndexd(1.25)");
    G(Indexdv)(&dv);
    judge4(GL_CURRENT_INDEX, 7.5, 0, 0, 0, "glIndexdv");
    G(Indexfv)(&fv);
    judge4(GL_CURRENT_INDEX, -2.25, 0, 0, 0, "glIndexfv");
    G(Indexiv)(&iv1);
    judge4(GL_CURRENT_INDEX, 9, 0, 0, 0, "glIndexiv");
    G(Indexsv)(&sv);
    judge4(GL_CURRENT_INDEX, -11, 0, 0, 0, "glIndexsv");
    G(Indexubv)(&ubv);
    judge4(GL_CURRENT_INDEX, 250, 0, 0, 0, "glIndexubv");
    /* a current value: allowed between glBegin and glEnd */
    G(Begin)(GL_POINTS);
    G(Indexf)(5.0f);
    G(Vertex2f)(1.0f, 1.0f);
    G(End)();
    CHECK(G(GetError)() == GL_NO_ERROR);
    CHECKF(F.lines == lines || strstr(F.last_line, "not implemented") == NULL, "%s", F.last_line);
    lines = F.lines;                    /* the point drawn logs its programs */
    judge4(GL_CURRENT_INDEX, 5, 0, 0, 0, "glIndexf in glBegin");
    G(ClearIndex)(-1.4f);
    judge4(GL_INDEX_CLEAR_VALUE, -1.4f, 0, 0, 0, "glClearIndex(-1.4)");
    G(GetIntegerv)(GL_INDEX_CLEAR_VALUE, &v);
    CHECK(v == -1);
    G(IndexMask)(0x0fu);
    judge4(GL_INDEX_WRITEMASK, 15, 0, 0, 0, "glIndexMask(15)");
    G(Enable)(GL_INDEX_LOGIC_OP);
    CHECK(G(IsEnabled)(GL_LOGIC_OP) == GL_TRUE);
    G(Disable)(GL_LOGIC_OP);
    CHECK(G(IsEnabled)(GL_INDEX_LOGIC_OP) == GL_FALSE);
    G(Enable)(GL_INDEX_LOGIC_OP);
    G(IndexPointer)(GL_SHORT, 4, idx);
    G(EnableClientState)(GL_INDEX_ARRAY);
    CHECK(G(GetError)() == GL_NO_ERROR);
    CHECKF(F.lines == lines, "colour index logged \"%s\"", F.last_line);
    /* a draw with the index array on, a clear: the RGBA context ignores the
     * index state (the draws log their programs: not counted) */
    G(VertexPointer)(2, GL_FLOAT, 0, pos);
    G(EnableClientState)(GL_VERTEX_ARRAY);
    G(DrawArrays)(GL_QUADS, 0, 4);
    G(Begin)(GL_POINTS);
    G(ArrayElement)(1);
    G(End)();
    G(Clear)(GL_COLOR_BUFFER_BIT);
    CHECK(G(GetError)() == GL_NO_ERROR);
    G(GetIntegerv)(GL_INDEX_ARRAY_TYPE, &v);
    CHECK(v == GL_SHORT);
    G(GetIntegerv)(GL_INDEX_ARRAY_STRIDE, &v);
    CHECK(v == 4);
    G(GetPointerv)(GL_INDEX_ARRAY_POINTER, &ptr);
    CHECK(ptr == (GLvoid *)idx);
    CHECK(G(IsEnabled)(GL_INDEX_ARRAY) == GL_TRUE);
    G(DisableClientState)(GL_INDEX_ARRAY);
    G(DisableClientState)(GL_VERTEX_ARRAY);
    G(IndexPointer)(GL_FLOAT, 0, NULL);
    G(VertexPointer)(4, GL_FLOAT, 0, NULL);
    CHECK(G(GetError)() == GL_NO_ERROR);
    CHECKF(strstr(F.last_line, "not implemented") == NULL, "%s", F.last_line);
    /* GL's errors: glClearIndex and glIndexMask outside glBegin/glEnd only */
    G(Begin)(GL_POINTS);
    G(ClearIndex)(3.0f);
    G(End)();
    CHECK(G(GetError)() == GL_INVALID_OPERATION);
    G(Begin)(GL_POINTS);
    G(IndexMask)(1u);
    G(End)();
    CHECK(G(GetError)() == GL_INVALID_OPERATION);
    judge4(GL_INDEX_CLEAR_VALUE, -1.4f, 0, 0, 0, "glClearIndex refused");
    judge4(GL_INDEX_WRITEMASK, 15, 0, 0, 0, "glIndexMask refused");
    G(Disable)(GL_INDEX_LOGIC_OP);
    G(IndexMask)(~0u);
    G(ClearIndex)(0.0f);
    G(Indexf)(1.0f);
    CHECK(G(GetError)() == GL_NO_ERROR);
}

/* E2: no accumulation buffer, as GL 1.1 says for a context without one */
static void accumulation(void)
{
    static const GLenum ops[5] = { GL_ACCUM, GL_LOAD, GL_RETURN, GL_MULT, GL_ADD };
    GLint iv[4];
    u32 k, lines;
    clear_errors();
    lines = F.lines;
    G(Accum)(GL_ACCUM, 0.5f);
    CHECK(G(GetError)() == GL_INVALID_OPERATION);
    CHECKF(F.lines > lines && strstr(F.last_line, "accumulation buffer") != NULL, "%s", F.last_line);
    lines = F.lines;
    for (k = 0; k < 5; k++) {
        G(Accum)(ops[k], 1.0f);
        CHECK(G(GetError)() == GL_INVALID_OPERATION);
    }
    CHECK(F.lines == lines);            /* once a context */
    G(Accum)(0x1234, 1.0f);
    CHECK(G(GetError)() == GL_INVALID_ENUM);
    G(Begin)(GL_POINTS);
    G(Accum)(GL_LOAD, 1.0f);
    G(End)();
    CHECK(G(GetError)() == GL_INVALID_OPERATION);
    /* the clear value, clamped to [-1, 1] */
    G(ClearAccum)(0.5f, -0.5f, 2.0f, -3.0f);
    CHECK(G(GetError)() == GL_NO_ERROR);
    judge4(GL_ACCUM_CLEAR_VALUE, 0.5, -0.5, 1, -1, "glClearAccum(0.5, -0.5, 2, -3)");
    G(GetIntegerv)(GL_ACCUM_CLEAR_VALUE, iv);
    CHECK(iv[0] == 1073741823 && iv[1] == -1073741824 && iv[2] == 2147483647 && iv[3] == (GLint)0x80000000u);
    G(Begin)(GL_POINTS);
    G(ClearAccum)(0.0f, 0.0f, 0.0f, 0.0f);
    G(End)();
    CHECK(G(GetError)() == GL_INVALID_OPERATION);
    judge4(GL_ACCUM_CLEAR_VALUE, 0.5, -0.5, 1, -1, "glClearAccum refused");
    /* glClear of the buffer that is not there: no error, nothing */
    G(Clear)(GL_ACCUM_BUFFER_BIT);
    G(Clear)(GL_COLOR_BUFFER_BIT | GL_ACCUM_BUFFER_BIT);
    CHECK(G(GetError)() == GL_NO_ERROR);
    G(ClearAccum)(0.0f, 0.0f, 0.0f, 0.0f);
    judge4(GL_ACCUM_RED_BITS, 0, 0, 0, 0, "no buffer");
    CHECK(G(GetError)() == GL_NO_ERROR);
}

int main(void)
{
    setup_opts = GL_OPT_EXT_TEST;       /* caps.c's pending limits answer, as on gl-gpu */
    CHECK(setup(W, H, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    walk();
    errors();
    conversions();
    accumulation();
    scan();
    teardown();
    /* as the guest has it (docs/history/plans/gl14-plan.md WP8): without
     * GL_OPT_EXT_TEST only the reported version and rows are in force, and
     * a name of a later version or of a pending row has no answer (walk
     * counts it, scan flags any answer outside the rows in force) */
    setup_opts = 0;
    CHECK(setup(W, H, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    printf("test_gl_get: as reported (GL_VERSION \"%s\"):\n", (const char *)G(GetString)(GL_VERSION));
    walk();
    scan();
    teardown();
    /* without GL_OPT_EXT_TEST (the guest) the reported limits answer (no
     * pending limit is left); a new screen, so that a first glEnable
     * would log */
    setup_opts = 0;
    CHECK(setup(W, H, GL_DRV_COLOR_B5G6R5, 16, 0) == 0);
    colour_index();
    {
        GLint v = SENT_I;
        G(GetIntegerv)(GL_MAX_LIST_NESTING, &v);
        CHECK(G(GetError)() == GL_NO_ERROR && v == GL_LIST_NESTING);
        G(GetIntegerv)(GL_MAX_NAME_STACK_DEPTH, &v);
        CHECK(G(GetError)() == GL_NO_ERROR && v == GL_NAME_DEPTH);
        G(GetIntegerv)(GL_ALPHA_BITS, &v);
        CHECK(v == 0);
        G(GetIntegerv)(GL_GREEN_BITS, &v);
        CHECK(v == 6);
        G(GetIntegerv)(GL_STENCIL_BITS, &v);
        CHECK(v == 0);
        G(GetIntegerv)(GL_ACCUM_ALPHA_BITS, &v);
        CHECK(v == 0 && G(GetError)() == GL_NO_ERROR);
        /* no S3TC row reported: no compressed format (texcomp.c) */
        G(GetIntegerv)(GL_NUM_COMPRESSED_TEXTURE_FORMATS, &v);
        CHECK(G(GetError)() == GL_NO_ERROR && v == (gl_has_s3tc() ? 3 : 0));
    }
    teardown();
    return done("test_gl_get");
}
