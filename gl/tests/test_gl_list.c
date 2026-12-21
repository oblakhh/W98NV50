/* SPDX-License-Identifier: MIT */
/* test_gl_list.c - display lists (gl/list.c, gl/gen/gl_list.c; GL 1.1 5.4;
 * docs/history/plans/gl11-plan.md WP1): the encoding (nodes, chunks, a node larger
 * than a chunk), every generated saver's round trip (a command called
 * directly, compiled and called, compiled and executed leaves the same
 * context and the same draw), what GL_COMPILE does not execute and what is
 * never compiled, names (glGenLists, glDeleteLists, glIsList, the base and
 * glCallLists' types), nesting and its limit, redefinition, the images'
 * unpacking, array draws, sharing, and memory (a list that cannot be
 * stored keeps its old definition; nothing leaks). */
#include "gltest.h"
#include "gen/gl_list.h"

#define X(name) ((gl_pfn_##name)gl_ext_table[GL_X_##name])

/* ------------------------------------------------------------ a context's snapshot */

/* everything a command can leave in the context, without the addresses
 * and the counts that differ between two runs, the bound textures'
 * parameters, and the last draw's vertices as the fake fetched them */
struct snap {
    struct gl_context c;
    GLuint bound[GL_TEX_UNITS];
    struct {
        GLenum minf, magf, ws, wt;
        GLfloat border[4], prio;
        u32 w, h;
    } tex[GL_TEX_UNITS];
    struct {                            /* the 3D binding (GL 1.2): its name, wrap r, level 0's size */
        GLuint name;
        GLenum wr;
        u32 w, h, d;
    } t3[GL_TEX_UNITS];
    u32 draws, dn, dprim;
    float attr[6][16][4];
};

static struct snap *snap_new(void)
{
    struct snap *s = (struct snap *)calloc(1, sizeof *s);
    u32 u, k;
    G(Flush)();
    s->c = *C;
    s->c.dr = NULL;
    s->c.vbuf = NULL;
    s->c.vcap = 0;
    s->c.ebuf = NULL;              /* imm.c's edge-flag buffer (WP5): a heap address */
    s->c.ecap = 0;
    s->c.ns = NULL;
    s->c.def = s->c.def_cube = s->c.def_1d = s->c.def_3d = s->c.px_tex = NULL;
    for (u = 0; u < GL_TEX_UNITS; u++) {
        const struct gl_texobj *t = C->bound[u], *t3 = C->bound_3d[u];
        s->c.bound[u] = s->c.bound_cube[u] = s->c.bound_1d[u] = s->c.bound_3d[u] = s->c.unit_obj[u] = NULL;
        s->t3[u].name = t3->name;
        s->t3[u].wr = t3->wrap_r;
        s->t3[u].w = t3->img[0].w;
        s->t3[u].h = t3->img[0].h;
        s->t3[u].d = t3->img[0].d;
        s->bound[u] = t->name;
        s->tex[u].minf = t->min_filter;
        s->tex[u].magf = t->mag_filter;
        s->tex[u].ws = t->wrap_s;
        s->tex[u].wt = t->wrap_t;
        memcpy(s->tex[u].border, t->border, sizeof t->border);
        s->tex[u].prio = t->priority;
        s->tex[u].w = t->img[0].w;
        s->tex[u].h = t->img[0].h;
    }
    for (k = 0; k < GL_ARR_COUNT; k++) s->c.arr[k].ptr = NULL;
    memset(s->c.lk, 0, sizeof s->c.lk);
    memset(&s->c.stat, 0, sizeof s->c.stat);
    for (k = 0; k < GL_MAPS; k++) s->c.map1[k].pts = s->c.map2[k].pts = NULL;
    s->c.list.ns = NULL;
    s->c.list.build = NULL;
    s->c.attrib = NULL;
    s->c.cattrib = NULL;
    s->c.sel.sel = NULL;
    s->c.sel.fb = NULL;
    s->c.dirty = 0;                     /* what is on the channel: a list flushes at other moments */
    s->draws = F.draw.draws;
    s->dprim = F.draw.draws ? F.draw.prim : 0;
    s->dn = F.draw.draws ? F.draw.n : 0;
    for (k = 0; k < s->dn && k < 6; k++) memcpy(s->attr[k], F.draw.attr[k], sizeof s->attr[k]);
    return s;
}

/* where two snapshots differ first: "" if nowhere */
static const char *snap_diff(const struct snap *a, const struct snap *b)
{
    static char where[64];
    const unsigned char *pa = (const unsigned char *)a, *pb = (const unsigned char *)b;
    size_t i;
    where[0] = 0;
    for (i = 0; i < sizeof *a; i++)
        if (pa[i] != pb[i]) {
            if (i < sizeof a->c) sprintf(where, "context byte %u", (unsigned)i);
            else sprintf(where, "after the context, byte %u", (unsigned)(i - sizeof a->c));
            break;
        }
    return where;
}

/* ------------------------------------------------------------ the commands */

static const GLfloat m16[16] = { 1, 0, 0, 0, 0, 2, 0, 0, 0, 0, 1, 0, 0.25f, -0.5f, 0, 1 };
static const GLfloat f4[4] = { 0.25f, 0.5f, 0.75f, 1.0f };
static const GLint i4[4] = { 0x10000000, 0x20000000, 0x40000000, 0x7fffffff };
static const GLdouble d4[4] = { 1.0, 0.5, -0.25, 2.0 };
static const GLdouble d16[16] = { 1, 0, 0, 0.5, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };

static void tri(void)
{
    G(Begin)(GL_TRIANGLES);
    G(Vertex2f)(-0.5f, -0.5f);
    G(Vertex2f)(0.75f, -0.5f);
    G(Vertex2f)(0.0f, 0.5f);
    G(End)();
}

static void t_begin(void) { tri(); }
static void t_vertex(void)
{
    static const GLfloat a[3] = { -0.5f, -0.25f, 0.5f }, b[2] = { 0.5f, -0.75f };
    G(Begin)(GL_TRIANGLES);
    G(Vertex3fv)(a);
    G(Vertex2fv)(b);
    G(Vertex3f)(0.0f, 0.5f, -0.5f);
    G(Vertex4f)(0.5f, 0.5f, 0.25f, 1.0f);
    G(Vertex4f)(1.0f, -1.0f, 0.5f, 2.0f);
    G(Vertex3f)(-0.5f, 0.75f, 0.0f);
    G(End)();
}
static void t_current(void)
{
    G(Color4f)(0.25f, 0.5f, 1.5f, -1.0f);
    G(TexCoord4f)(0.5f, 0.25f, 0.0f, 1.0f);
    G(Normal3f)(0.0f, 1.0f, 0.0f);
    X(MultiTexCoord4fARB)(GL_TEXTURE1_ARB, 1.0f, 2.0f, 3.0f, 1.0f);
    G(EdgeFlag)(GL_FALSE);
    G(Indexf)(3.0f);
    tri();
    G(Color4ub)(1, 2, 3, 4);
    tri();
}
static void t_rect(void) { G(Rectf)(-0.5f, -0.5f, 0.5f, 0.25f); }
static void t_matrix(void)
{
    G(MatrixMode)(GL_PROJECTION);
    G(LoadMatrixf)(m16);
    G(MatrixMode)(GL_MODELVIEW);
    G(LoadIdentity)();
    G(PushMatrix)();
    G(Scalef)(9.0f, 9.0f, 9.0f);
    G(PopMatrix)();
    G(MultMatrixf)(m16);
    G(Translatef)(0.25f, 0.0f, 0.5f);
    G(Rotatef)(90.0f, 0.0f, 0.0f, 1.0f);
    G(Scalef)(0.5f, 2.0f, 1.0f);
    G(Ortho)(-2.0, 2.0, -1.0, 1.0, -1.0, 3.0);
    G(MatrixMode)(GL_TEXTURE);
    G(Frustum)(-1.0, 1.0, -0.5, 0.5, 1.0, 10.0);
    tri();
}
static void t_enable(void)
{
    G(Enable)(GL_BLEND);
    G(Enable)(GL_SCISSOR_TEST);
    G(Disable)(GL_DITHER);
}
static void t_clear(void)
{
    G(ClearColor)(0.25f, 0.5f, 0.75f, 1.0f);
    G(ClearDepth)(0.5);
    G(ClearStencil)(3);
    G(ClearIndex)(2.0f);
    G(ClearAccum)(0.5f, 0.25f, 0.0f, 1.0f);
    G(Clear)(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
}
static void t_viewport(void)
{
    G(Viewport)(1, 2, 30, 20);
    G(DepthRange)(0.25, 0.75);
    G(Scissor)(3, 4, 10, 12);
}
static void t_raster(void)
{
    G(ShadeModel)(GL_FLAT);
    G(FrontFace)(GL_CW);
    G(CullFace)(GL_FRONT);
    G(PolygonMode)(GL_FRONT, GL_LINE);
    G(PolygonOffset)(1.5f, 2.0f);
    G(LineWidth)(1.0f);
    G(PointSize)(1.0f);
    G(LineStipple)(2, 0xf0f0);
    G(LogicOp)(GL_XOR);
    G(Hint)(GL_FOG_HINT, GL_NICEST);
}
static void t_tests(void)
{
    G(AlphaFunc)(GL_GREATER, 0.5f);
    G(BlendFunc)(GL_SRC_ALPHA, GL_ONE);
    G(DepthFunc)(GL_LEQUAL);
    G(DepthMask)(GL_FALSE);
    G(ColorMask)(GL_TRUE, GL_FALSE, GL_TRUE, GL_FALSE);
    G(IndexMask)(0xf0u);
    G(StencilFunc)(GL_EQUAL, 5, 0x7f);
    G(StencilOp)(GL_KEEP, GL_INCR, GL_REPLACE);
    G(StencilMask)(0x3c);
    G(DrawBuffer)(GL_FRONT);
    G(ReadBuffer)(GL_FRONT);
}
static void t_fog(void)
{
    G(Fogf)(GL_FOG_DENSITY, 0.5f);
    G(Fogfv)(GL_FOG_COLOR, f4);
    G(Fogi)(GL_FOG_MODE, GL_LINEAR);
    G(Fogfv)(GL_FOG_END, f4);
}
static void t_fogiv(void)
{
    G(Fogiv)(GL_FOG_COLOR, i4);
    G(Fogiv)(GL_FOG_START, i4 + 3);
}
static void t_tex(void)
{
    static const GLuint names[2] = { 5, 6 };
    static const GLint clamp = GL_CLAMP;
    G(BindTexture)(GL_TEXTURE_2D, 5);
    G(TexParameterf)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, (GLfloat)GL_NEAREST);
    G(TexParameterfv)(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, f4);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    G(TexParameteriv)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, &clamp);
    G(TexEnvf)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, (GLfloat)GL_DECAL);
    G(TexEnvfv)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, f4);
    G(PrioritizeTextures)(2, names, f4);
    X(ActiveTextureARB)(GL_TEXTURE1_ARB);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_BLEND);
    G(TexEnviv)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, i4);
    G(BindTexture)(GL_TEXTURE_2D, 6);
}
static void t_copytex(void)
{
    G(CopyTexImage1D)(GL_TEXTURE_1D, 0, GL_RGB, 0, 0, 8, 0);
    G(CopyTexImage2D)(GL_TEXTURE_2D, 0, GL_RGB, 0, 0, 8, 8, 0);
    G(CopyTexSubImage1D)(GL_TEXTURE_1D, 0, 1, 2, 3, 4);
    G(CopyTexSubImage2D)(GL_TEXTURE_2D, 0, 1, 2, 3, 4, 2, 2);
}
static void t_light(void)
{
    G(ClipPlane)(GL_CLIP_PLANE0, d4);
    G(Lightf)(GL_LIGHT0, GL_SPOT_EXPONENT, 2.0f);
    G(Lightfv)(GL_LIGHT1, GL_DIFFUSE, f4);
    G(Lightfv)(GL_LIGHT1, GL_SPOT_DIRECTION, f4);
    G(Lighti)(GL_LIGHT0, GL_SPOT_CUTOFF, 45);
    G(Lightiv)(GL_LIGHT2, GL_AMBIENT, i4);
    G(Lightiv)(GL_LIGHT2, GL_LINEAR_ATTENUATION, i4 + 3);
    G(LightModelf)(GL_LIGHT_MODEL_LOCAL_VIEWER, 1.0f);
    G(LightModelfv)(GL_LIGHT_MODEL_AMBIENT, f4);
    G(LightModeli)(GL_LIGHT_MODEL_TWO_SIDE, 0);
}
static void t_material(void)
{
    G(LightModeliv)(GL_LIGHT_MODEL_AMBIENT, i4);
    G(Materialf)(GL_FRONT, GL_SHININESS, 20.0f);
    G(Materialfv)(GL_FRONT_AND_BACK, GL_SPECULAR, f4);
    G(Materiali)(GL_BACK, GL_SHININESS, 7);
    G(Materialiv)(GL_FRONT, GL_EMISSION, i4);
    G(Materialfv)(GL_FRONT, GL_COLOR_INDEXES, f4);
    G(ColorMaterial)(GL_FRONT, GL_DIFFUSE);
}
static void t_texgen(void)
{
    static const GLint mode = GL_OBJECT_LINEAR, plane[4] = { 1, 2, 3, 4 };
    static const GLdouble dmode = GL_EYE_LINEAR;
    static const GLfloat fmode = GL_SPHERE_MAP;
    G(TexGend)(GL_S, GL_TEXTURE_GEN_MODE, (GLdouble)GL_OBJECT_LINEAR);
    G(TexGendv)(GL_S, GL_OBJECT_PLANE, d4);
    G(TexGendv)(GL_T, GL_TEXTURE_GEN_MODE, &dmode);
    G(TexGenf)(GL_R, GL_TEXTURE_GEN_MODE, (GLfloat)GL_EYE_LINEAR);
    G(TexGenfv)(GL_T, GL_EYE_PLANE, f4);
    G(TexGenfv)(GL_S, GL_TEXTURE_GEN_MODE, &fmode);
    G(TexGeni)(GL_Q, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    G(TexGeniv)(GL_Q, GL_OBJECT_PLANE, plane);
    G(TexGeniv)(GL_T, GL_TEXTURE_GEN_MODE, &mode);
}
static void t_lists(void)
{
    G(ListBase)(5);
    G(CallList)(77);                    /* not defined: nothing */
}
static void t_attrib(void)
{
    /* the pop takes GL_BLEND back off; the second push stays on the stack
     * (GL_ATTRIB_STACK_DEPTH 1: the case's visible effect, attrib.c) */
    G(PushAttrib)(GL_ENABLE_BIT);
    G(Enable)(GL_BLEND);
    G(PopAttrib)();
    G(PushAttrib)(GL_COLOR_BUFFER_BIT);
}
static void t_pixel(void)
{
    G(PixelTransferf)(GL_RED_SCALE, 2.0f);
    G(PixelZoom)(2.0f, -3.0f);
    G(RasterPos4f)(0.25f, 0.5f, 0.0f, 1.0f);
    G(CopyPixels)(0, 0, 4, 4, GL_COLOR);
    G(Accum)(GL_LOAD, 1.0f);
}
static void t_eval(void)
{
    G(MapGrid1f)(4, 0.0f, 2.0f);
    G(MapGrid2f)(4, 0.0f, 2.0f, 3, -1.0f, 1.0f);
    G(EvalCoord1f)(0.5f);
    G(EvalCoord2f)(0.5f, 0.25f);
    G(EvalPoint1)(1);
    G(EvalPoint2)(1, 2);
    G(EvalMesh1)(GL_LINE, 0, 4);
    G(EvalMesh2)(GL_FILL, 0, 4, 0, 3);
}
/* GL 1.2 and 1.3's commands of glext.in (docs/history/plans/gl13-plan.md 3.3),
 * through their table entries. GL 1.2's 3D images (WP3): a 4 x 2 x 2
 * texture bound to 3 under an unpack state with image height and skip
 * images (taken at compile time), a sub-image and a copy into it. GL
 * 1.3's (WP6): the transposes, the sample coverage, the compressed images
 * (no format: GL_INVALID_ENUM, the error the round trip compares; the
 * nodes' bytes are checked in main) */
static void t_gl13(void)
{
    static const GLubyte img[4] = { 1, 2, 3, 4 };
    static GLubyte vol[4 * 3 * 4 * 4];
    u32 i;
    for (i = 0; i < sizeof vol; i++) vol[i] = (GLubyte)(i * 7 + 3);
    G(BindTexture)(GL_TEXTURE_3D, 3);
    G(TexParameteri)(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_CLAMP);
    G(PixelStorei)(GL_UNPACK_IMAGE_HEIGHT, 3);
    G(PixelStorei)(GL_UNPACK_SKIP_IMAGES, 1);
    X(TexImage3D)(GL_TEXTURE_3D, 0, GL_RGBA, 4, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, vol);
    G(PixelStorei)(GL_UNPACK_IMAGE_HEIGHT, 0);
    G(PixelStorei)(GL_UNPACK_SKIP_IMAGES, 0);
    X(TexSubImage3D)(GL_TEXTURE_3D, 0, 1, 1, 1, 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, img);
    X(CopyTexSubImage3D)(GL_TEXTURE_3D, 0, 0, 0, 1, 1, 2, 3, 1);
    X(LoadTransposeMatrixf)(m16);
    X(MultTransposeMatrixd)(d16);
    X(SampleCoverage)(0.5f, GL_TRUE);
    X(MultTransposeMatrixf)(m16);
    X(LoadTransposeMatrixd)(d16);
    X(CompressedTexImage2D)(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGB, 4, 4, 0, 4, img);
    X(CompressedTexSubImage1D)(GL_TEXTURE_1D, 0, 0, 4, GL_COMPRESSED_RGB, 4, img);
    X(CompressedTexImage3D)(GL_TEXTURE_3D, 0, GL_COMPRESSED_RGBA, 4, 4, 4, 0, 4, img);
    X(CompressedTexImage1D)(GL_TEXTURE_1D, 0, 0x83f0, 4, 0, -1, img);     /* a negative size: no bytes kept */
    X(CompressedTexSubImage3D)(GL_TEXTURE_3D, 0, 0, 0, 0, 1, 1, 1, GL_COMPRESSED_RGBA, 4, img);
    X(CompressedTexSubImage2D)(GL_TEXTURE_2D, 0, 0, 0, 4, 4, GL_RGBA, 0, NULL);
}
/* in selection (su_case: the name stack's commands are ignored outside it, 5.2) */
static void t_names(void)
{
    G(InitNames)();
    G(PushName)(3);
    G(PushName)(7);
    G(LoadName)(4);
    G(PopName)();
    G(PassThrough)(1.5f);               /* ignored here; its effect: test_gl_select */
}

/* GL 1.4's fixed commands of glext.in (docs/history/plans/gl14-plan.md 3.3), through
 * their table entries, under GL_OPT_EXT_TEST (the pending rows in force):
 * WP1's built (the blend state, the window position), the others skeletons
 * until their packages (WP4, WP5) build them, each the stub's
 * GL_INVALID_OPERATION called and compiled alike; glPointParameterfv with
 * the attenuation's three values */
static void t_gl14(void)
{
    static const GLfloat att[3] = { 1.0f, 0.5f, 0.25f };
    X(BlendColor)(0.25f, 0.5f, 0.75f, 1.0f);
    X(BlendEquation)(GL_MAX);
    X(BlendFuncSeparate)(GL_CONSTANT_COLOR, GL_SRC_COLOR, GL_ONE_MINUS_CONSTANT_ALPHA, GL_DST_COLOR);
    X(PointParameterf)(GL_POINT_SIZE_MIN, 2.0f);
    X(PointParameterfv)(GL_POINT_DISTANCE_ATTENUATION, att);
    X(WindowPos3f)(1.0f, 2.0f, 0.5f);
    X(SecondaryColor3f)(0.25f, 0.5f, 0.75f);
    X(FogCoordf)(3.0f);
}

static const struct { const char *name; void (*fn)(void); } cases[] = {
    { "begin", t_begin }, { "vertex", t_vertex }, { "current", t_current }, { "rect", t_rect },
    { "matrix", t_matrix }, { "enable", t_enable }, { "clear", t_clear }, { "viewport", t_viewport },
    { "raster", t_raster }, { "tests", t_tests }, { "fog", t_fog }, { "fogiv", t_fogiv }, { "tex", t_tex },
    { "copytex", t_copytex }, { "light", t_light }, { "material", t_material }, { "texgen", t_texgen },
    { "lists", t_lists }, { "attrib", t_attrib }, { "pixel", t_pixel }, { "eval", t_eval }, { "names", t_names },
    { "gl13", t_gl13 }, { "gl14", t_gl14 },
};

static int su(void) { return setup(64, 48, GL_DRV_COLOR_BGRA8, 24, 8); }

/* the context a case runs in: a fresh one, for "names" in selection mode */
static int su_case(const char *name)
{
    static GLuint selbuf[16];
    int r;
    /* GL 1.2's 3D textures before their version; GL 1.4's pending rows */
    setup_opts = !strcmp(name, "gl13") || !strcmp(name, "gl14") ? GL_OPT_EXT_TEST : 0;
    r = su();
    setup_opts = 0;
    if (!r && !strcmp(name, "names")) {
        G(SelectBuffer)(16, selbuf);
        G(RenderMode)(GL_SELECT);
    }
    return r;
}

/* the opcodes of list `name` into seen[]; the nodes' count */
static u32 ops_of(GLuint name, unsigned char *seen)
{
    u32 i, op, words;
    for (i = 0; gl_list_peek(C, name, i, &op, &words, NULL, NULL); i++)
        if (seen && op < GL_LO_COUNT) seen[op] = 1;
    return i;
}

/* ------------------------------------------------------------ memory */

static void *(*real_alloc)(void *, u32);
static void (*real_free)(void *, void *);
static int fail_in = -1;                /* the allocation that fails, counted down; -1: none */
static int live;

static void *t_alloc(void *ctx, u32 n)
{
    if (fail_in == 0) return NULL;
    if (fail_in > 0) fail_in--;
    live++;
    return real_alloc(ctx, n);
}

static void t_free(void *ctx, void *p)
{
    live--;
    real_free(ctx, p);
}

static void hook_alloc(void)
{
    real_alloc = gl_scr.os.mem_alloc;
    real_free = gl_scr.os.mem_free;
    gl_scr.os.mem_alloc = t_alloc;
    gl_scr.os.mem_free = t_free;
    live = 0;
    fail_in = -1;
}

static void unhook_alloc(void)
{
    gl_scr.os.mem_alloc = real_alloc;
    gl_scr.os.mem_free = real_free;
}

int main(void)
{
    unsigned char seen[GL_LO_COUNT];
    struct snap *s0, *a, *b;
    u32 i, k, op, words, total, chunks;
    const u32 *p;
    GLint iv[4];

    /* ---- the tables: every command has an entry number and a name; the fixed and the custom ones */
    {
        u32 fixed = 0;
        for (i = 0; i < GL_LO_COUNT; i++) {
            CHECKF(gl_lo_entry[i] < GL_E_COUNT + GL_X_COUNT, "op %u", i);
            if (gl_lo_entry[i] < GL_E_COUNT) CHECKF(!strcmp(gl_lo_names[i], gl_entry_names[gl_lo_entry[i]]), "op %u", i);
            else CHECKF(!strcmp(gl_lo_names[i], gl_ext_names[gl_lo_entry[i] - GL_E_COUNT]), "op %u", i);
            fixed += gl_lo_fixed[i];
        }
        CHECK(GL_LO_COUNT == 162 && fixed == 131);     /* GL 1.1's 138 and 119, then GL 1.2 and 1.3's, 1.4's, the paletted tables' two (custom) */
        CHECK(gl_lo_fixed[GL_LO_Begin] && !gl_lo_fixed[GL_LO_TexImage2D] && !gl_lo_fixed[GL_LO_CallLists]);
    }

    /* ---- every generated saver's round trip: the commands called
     * directly (a), compiled under GL_COMPILE (nothing happens: the fresh
     * context s0) and called (a again), compiled and executed (a) */
    memset(seen, 0, sizeof seen);
    for (i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        CHECK(su_case(cases[i].name) == 0);
        s0 = snap_new();
        teardown();
        CHECK(su_case(cases[i].name) == 0);
        cases[i].fn();
        a = snap_new();
        CHECKF(snap_diff(s0, a)[0], "%s: the commands leave nothing to compare", cases[i].name);
        teardown();

        CHECK(su_case(cases[i].name) == 0);
        G(NewList)(1, GL_COMPILE);
        CHECK(C->list.compiling && C->list.mode == GL_COMPILE && C->list.index == 1);
        cases[i].fn();
        G(EndList)();
        CHECK(!C->list.compiling && C->list.mode == 0 && C->list.index == 0 && C->list.build == NULL);
        b = snap_new();
        CHECKF(!snap_diff(s0, b)[0], "%s: GL_COMPILE executed something: %s", cases[i].name, snap_diff(s0, b));
        free(b);
        CHECKF(ops_of(1, seen) > 0, "%s: an empty list", cases[i].name);
        G(CallList)(1);
        b = snap_new();
        CHECKF(!snap_diff(a, b)[0], "%s: the list called differs from the commands: %s", cases[i].name, snap_diff(a, b));
        free(b);
        teardown();

        CHECK(su_case(cases[i].name) == 0);
        G(NewList)(1, GL_COMPILE_AND_EXECUTE);
        cases[i].fn();
        G(EndList)();
        b = snap_new();
        CHECKF(!snap_diff(a, b)[0], "%s: GL_COMPILE_AND_EXECUTE differs from the commands: %s", cases[i].name,
               snap_diff(a, b));
        free(b);
        free(a);
        free(s0);
        teardown();
    }
    for (i = 0; i < GL_LO_COUNT; i++)
        if (gl_lo_fixed[i]) CHECKF(seen[i], "%s: no case compiles it", gl_lo_names[i]);

    /* ---- the encoding */
    CHECK(su() == 0);
    {
        static const GLdouble eq[4] = { 1.0, -2.0, 0.5, 4.0 };
        GLdouble d;
        GLfloat f;
        G(NewList)(3, GL_COMPILE);
        G(Begin)(GL_QUADS);
        G(Vertex3f)(1.0f, 2.0f, 3.0f);
        G(Color3ub)(10, 20, 30);        /* derived: saved as its canonical form */
        G(Vertex2d)(0.5, 0.25);
        G(End)();
        G(ClearDepth)(0.125);
        G(ClipPlane)(GL_CLIP_PLANE1, eq);
        G(Lightfv)(GL_LIGHT0, GL_SPOT_DIRECTION, f4);
        G(Fogfv)(GL_FOG_COLOR, NULL);   /* no values: not saved */
        G(LoadIdentity)();
        G(EndList)();
        CHECK(G(GetError)() == GL_NO_ERROR && ops_of(3, NULL) == 9);
        p = gl_list_peek(C, 3, 0, &op, &words, &total, &chunks);
        CHECK(p && op == GL_LO_Begin && words == 1 && p[0] == GL_QUADS && chunks == 1);
        p = gl_list_peek(C, 3, 1, &op, &words, NULL, NULL);
        CHECK(p && op == GL_LO_Vertex3f && words == 3 && p[0] == gl_fui(1.0f) && p[2] == gl_fui(3.0f));
        p = gl_list_peek(C, 3, 2, &op, &words, NULL, NULL);
        CHECK(p && op == GL_LO_Color4ub && words == 4 && p[0] == 10 && p[1] == 20 && p[2] == 30 && p[3] == 255);
        p = gl_list_peek(C, 3, 3, &op, &words, NULL, NULL);
        CHECK(p && op == GL_LO_Vertex4f && words == 4 && p[0] == gl_fui(0.5f) && p[2] == gl_fui(0.0f) &&
              p[3] == gl_fui(1.0f));
        p = gl_list_peek(C, 3, 4, &op, &words, NULL, NULL);
        CHECK(p && op == GL_LO_End && words == 0);
        p = gl_list_peek(C, 3, 5, &op, &words, NULL, NULL);
        CHECK(p && op == GL_LO_ClearDepth && words == 2);
        memcpy(&d, p, sizeof d);
        CHECK(d == 0.125);
        p = gl_list_peek(C, 3, 6, &op, &words, NULL, NULL);
        CHECK(p && op == GL_LO_ClipPlane && words == 1 + 1 + 8 && p[0] == GL_CLIP_PLANE1 && p[1] == 4);
        memcpy(&d, p + 2 + 6, sizeof d);
        CHECK(d == 4.0);
        p = gl_list_peek(C, 3, 7, &op, &words, NULL, NULL);
        CHECK(p && op == GL_LO_Lightfv && words == 2 + 1 + 3 && p[1] == GL_SPOT_DIRECTION && p[2] == 3);
        memcpy(&f, p + 5, sizeof f);
        CHECK(f == 0.75f);
        p = gl_list_peek(C, 3, 8, &op, &words, &total, NULL);
        CHECK(p && op == GL_LO_LoadIdentity && words == 0);
        CHECK(total == 9 + 1 + 3 + 4 + 4 + 0 + 2 + 10 + 6 + 0);
        CHECK(!gl_list_peek(C, 3, 9, &op, &words, NULL, NULL) && !gl_list_peek(C, 4, 0, &op, &words, NULL, NULL));
    }
    /* chunks: the first of 64 words, each further one four times the last
     * up to 16380; no node spans two (the replay draws every vertex) */
    {
        u32 n = 30000;
        G(NewList)(4, GL_COMPILE);
        G(Begin)(GL_POINTS);
        for (i = 0; i < n; i++) G(Vertex3f)((GLfloat)i, 1.0f, 0.0f);
        G(End)();
        G(EndList)();
        CHECK(ops_of(4, NULL) == n + 2);
        p = gl_list_peek(C, 4, n, &op, &words, &total, &chunks);
        CHECK(p && op == GL_LO_Vertex3f && p[0] == gl_fui((GLfloat)(n - 1)));
        CHECK(total == 4 * n + 3);
        /* 64 + 256 + 1024 + 4096 + 16380 * 7 = 120100 words of room (the last words of a chunk may stay free) */
        CHECKF(chunks == 11, "%u chunks", chunks);
        G(CallList)(4);
        G(Flush)();
        CHECK(G(GetError)() == GL_NO_ERROR && F.draw.n == n && F.draw.prim == GL_POINTS);
        CHECK(F.draw.attr[n - 1][0][0] == (float)(n - 1) || F.draw.attr[n - 1][1][0] == (float)(n - 1) ||
              F.draw.attr[n - 1][2][0] == (float)(n - 1));
    }
    /* a node larger than a chunk: the long header and a chunk of its own */
    {
        static GLubyte img[256 * 256 * 4];
        for (i = 0; i < sizeof img; i++) img[i] = (GLubyte)(i * 7u + (i >> 9));
        G(BindTexture)(GL_TEXTURE_2D, 9);
        G(NewList)(5, GL_COMPILE);
        G(Enable)(GL_TEXTURE_2D);
        G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 256, 256, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
        G(Disable)(GL_TEXTURE_2D);
        G(EndList)();
        CHECK(C->bound[0]->img[0].w == 0);
        p = gl_list_peek(C, 5, 1, &op, &words, &total, &chunks);
        CHECK(p && op == GL_LO_TexImage2D && words == 8 + 1 + 65536 && chunks == 3 && total == 2 + 2 + words + 2);
        CHECK(p[0] == GL_TEXTURE_2D && p[3] == 256 && p[4] == 256 && p[6] == GL_RGBA && p[7] == GL_UNSIGNED_BYTE &&
              p[8] == 1 && !memcmp(p + 9, img, sizeof img));
        CHECK(gl_list_peek(C, 5, 2, &op, &words, NULL, NULL) && op == GL_LO_Disable);
        G(CallList)(5);
        CHECK(G(GetError)() == GL_NO_ERROR && C->bound[0]->img[0].w == 256 && C->bound[0]->img[0].h == 256);
        G(BindTexture)(GL_TEXTURE_2D, 0);
    }
    teardown();

    /* ---- what is never compiled: executed at once while a list is compiled */
    CHECK(su() == 0);
    {
        static const GLfloat verts[6] = { 0, 0, 1, 0, 0, 1 };
        GLuint tex = 0;
        GLfloat fv[4];
        G(NewList)(1, GL_COMPILE);
        G(PixelStorei)(GL_UNPACK_ALIGNMENT, 2);
        G(PixelStoref)(GL_PACK_ALIGNMENT, 8.0f);
        CHECK(C->unpack.alignment == 2 && C->pack.alignment == 8);
        G(GetIntegerv)(GL_LIST_INDEX, iv);
        G(GetIntegerv)(GL_LIST_MODE, iv + 1);
        CHECK(iv[0] == 1 && iv[1] == GL_COMPILE);
        G(Enable)(GL_BLEND);
        CHECK(G(IsEnabled)(GL_BLEND) == GL_FALSE);          /* compiled, not executed; the query runs */
        G(GenTextures)(1, &tex);
        CHECK(tex != 0 && G(IsTexture)(tex) == GL_FALSE);
        G(BindTexture)(GL_TEXTURE_2D, tex);                 /* compiled */
        CHECK(C->bound[0]->name == 0);
        G(DeleteTextures)(1, &tex);
        G(EnableClientState)(GL_VERTEX_ARRAY);
        G(VertexPointer)(2, GL_FLOAT, 0, verts);
        CHECK(C->arr[GL_ARR_VERTEX].on && C->arr[GL_ARR_VERTEX].ptr == (const GLubyte *)verts);
        G(DisableClientState)(GL_VERTEX_ARRAY);
        CHECK(!C->arr[GL_ARR_VERTEX].on);
        G(GetFloatv)(GL_CURRENT_COLOR, fv);
        CHECK(fv[0] == 1.0f);
        CHECK(G(IsList)(1) == GL_FALSE);                    /* not before glEndList */
        CHECK(G(GenLists)(1) == 1 && G(IsList)(1) == GL_TRUE);
        G(DeleteLists)(1, 1);
        G(Flush)();
        G(Finish)();
        CHECK(G(GetError)() == GL_NO_ERROR);
        G(Scissor)(0, 0, -1, -1);                           /* compiled: its error comes when the list runs */
        CHECK(G(GetError)() == GL_NO_ERROR);
        G(EndList)();
        CHECK(ops_of(1, NULL) == 3);
        G(GetIntegerv)(GL_LIST_INDEX, iv);
        G(GetIntegerv)(GL_LIST_MODE, iv + 1);
        CHECK(iv[0] == 0 && iv[1] == 0);
        G(CallList)(1);
        CHECK(G(GetError)() == GL_INVALID_VALUE && G(IsEnabled)(GL_BLEND) == GL_TRUE);
        CHECK(strstr(F.last_line, "glScissor: GL error 501") != NULL);      /* named by the command */
    }
    teardown();

    /* ---- GL 1.3 (docs/history/plans/gl13-plan.md WP6): the proxies of 5.4 are
     * executed when compiled (glTexImage1D/2D/3D of GL_PROXY_TEXTURE_*,
     * the cube map's among them), glGetCompressedTexImage too; a compressed
     * image keeps imageSize bytes as given and raises its error at the run */
    setup_opts = GL_OPT_EXT_TEST;
    CHECK(su() == 0);
    setup_opts = 0;
    {
        static const GLubyte bytes[7] = { 9, 8, 7, 6, 5, 4, 3 };
        GLubyte out[4] = { 1, 1, 1, 1 };
        G(NewList)(6, GL_COMPILE);
        G(TexImage2D)(GL_PROXY_TEXTURE_2D, 0, GL_RGBA, 8, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        G(TexImage1D)(GL_PROXY_TEXTURE_1D, 0, GL_RGBA, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        G(TexImage2D)(GL_PROXY_TEXTURE_CUBE_MAP_ARB, 0, GL_RGBA, 32, 32, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        if (gl_has_tex3d()) X(TexImage3D)(GL_PROXY_TEXTURE_3D, 0, GL_RGBA, 4, 4, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        CHECK(C->proxy[1][0].w == 8 && C->proxy[0][0].w == 16 && C->proxy[3][0].w == 32 &&
              (!gl_has_tex3d() || C->proxy[2][0].d == 2));
        X(GetCompressedTexImage)(GL_TEXTURE_2D, 0, out);
        CHECK(G(GetError)() == GL_INVALID_OPERATION && out[0] == 1);    /* now: level 0 is not compressed */
        X(CompressedTexImage2D)(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGBA, 4, 4, 0, 7, bytes);
        CHECK(G(GetError)() == GL_NO_ERROR);
        G(EndList)();
        CHECK(ops_of(6, NULL) == 1);
        p = gl_list_peek(C, 6, 0, &op, &words, NULL, NULL);
        CHECK(p && op == GL_LO_CompressedTexImage2D && words == 7 + 1 + 2 && p[0] == GL_TEXTURE_2D &&
              p[2] == GL_COMPRESSED_RGBA && p[6] == 7 && p[7] == 1 && !memcmp(p + 8, bytes, 7) &&
              ((const GLubyte *)(p + 8))[7] == 0);
        G(CallList)(6);
        CHECK(G(GetError)() == GL_INVALID_ENUM);
        /* a proxy of another dimensionality is compiled: no error now, its
         * GL_INVALID_ENUM when the list runs (5.4; Mesa's save_TexImage1D) */
        G(NewList)(8, GL_COMPILE);
        G(TexImage1D)(GL_PROXY_TEXTURE_2D, 0, GL_RGBA, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        G(TexImage2D)(GL_PROXY_TEXTURE_1D, 0, GL_RGBA, 8, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        CHECK(G(GetError)() == GL_NO_ERROR);
        G(EndList)();
        CHECK(ops_of(8, NULL) == 2);
        G(CallList)(8);
        CHECK(G(GetError)() == GL_INVALID_ENUM);
        if (gl_caps_core(13)) {         /* a generic format in glTexImage2D compiles and stores its base format */
            G(BindTexture)(GL_TEXTURE_2D, 4);
            G(NewList)(7, GL_COMPILE);
            G(TexImage2D)(GL_TEXTURE_2D, 0, GL_COMPRESSED_LUMINANCE, 2, 2, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, bytes);
            G(EndList)();
            CHECK(C->bound[0]->img[0].w == 0);
            G(CallList)(7);
            CHECK(G(GetError)() == GL_NO_ERROR && C->bound[0]->img[0].w == 2 &&
                  C->bound[0]->img[0].internal == GL_LUMINANCE && C->bound[0]->img[0].base == GL_BASE_LUMINANCE);
            G(BindTexture)(GL_TEXTURE_2D, 0);
        }
    }
    teardown();

    /* ---- names */
    CHECK(su() == 0);
    {
        static const GLubyte ub[3] = { 1, 2, 3 };
        static const GLbyte sb[3] = { -1, 0, 1 };
        static const GLshort ss[3] = { -1, 0, 1 };
        static const GLushort us[3] = { 1, 2, 3 };
        static const GLint si[3] = { -1, 0, 1 };
        static const GLuint ui[3] = { 1, 2, 3 };
        static const GLfloat fl[3] = { 1.0f, 2.9f, 3.5f };
        static const GLubyte b2[6] = { 0, 1, 0, 2, 1, 4 }, b3[9] = { 0, 0, 1, 0, 0, 2, 0, 1, 4 };
        static const GLubyte b4[12] = { 0, 0, 0, 1, 0, 0, 0, 2, 0, 0, 1, 4 };
        GLuint n, m;
        /* undefined lists: nothing, no error, no log line; inside glBegin/glEnd too */
        F.lines = 0;
        G(CallList)(1);
        G(CallList)(0);
        G(CallList)(0xffffffffu);
        G(CallLists)(3, GL_UNSIGNED_BYTE, ub);
        G(CallLists)(3, GL_FLOAT, NULL);
        G(CallLists)(0, GL_UNSIGNED_BYTE, NULL);
        CHECK(G(GetError)() == GL_NO_ERROR && F.lines == 0);
        CHECK(G(IsList)(1) == GL_FALSE && G(IsList)(0) == GL_FALSE);
        G(DeleteLists)(1, 10);
        G(DeleteLists)(0, 0);
        G(DeleteLists)(5, 0x7fffffff);
        CHECK(G(GetError)() == GL_NO_ERROR);
        G(DeleteLists)(1, -1);
        CHECK(G(GetError)() == GL_INVALID_VALUE);
        G(CallLists)(-1, GL_UNSIGNED_BYTE, ub);
        CHECK(G(GetError)() == GL_INVALID_VALUE);
        G(CallLists)(1, GL_DOUBLE, ub);
        CHECK(G(GetError)() == GL_INVALID_ENUM);
        /* glGenLists: a range of names in a row that are no lists, made empty lists */
        CHECK(G(GenLists)(0) == 0 && G(GetError)() == GL_NO_ERROR);
        CHECK(G(GenLists)(-1) == 0 && G(GetError)() == GL_INVALID_VALUE);
        n = G(GenLists)(3);
        CHECK(n == 1 && G(IsList)(1) && G(IsList)(2) && G(IsList)(3) && !G(IsList)(4));
        G(NewList)(6, GL_COMPILE);
        G(EndList)();
        CHECK(G(IsList)(6) == GL_TRUE);
        m = G(GenLists)(3);                 /* 4, 5 are free but 6 is not: the next three in a row */
        CHECK(m == 7 && G(IsList)(9) && !G(IsList)(10) && !G(IsList)(4));
        m = G(GenLists)(2);
        CHECK(m == 10);
        G(DeleteLists)(2, 7);               /* 2..8 */
        CHECK(G(IsList)(1) && !G(IsList)(2) && !G(IsList)(6) && !G(IsList)(8) && G(IsList)(9) && G(IsList)(11));
        G(DeleteLists)(0xfffffffeu, 0x7fffffff);    /* wraps over 0: 1 goes, 9..11 too */
        CHECK(!G(IsList)(1) && !G(IsList)(9) && !G(IsList)(11));
        CHECK(gl_list_count(C) == 0);
        /* glGenLists, glIsList, glDeleteLists, glNewList, glEndList inside glBegin/glEnd */
        /* (glGetError there is an error itself: the context's error is read) */
#define ERR_IN_BEGIN() (C->error == GL_INVALID_OPERATION ? (C->error = GL_NO_ERROR, 1) : 0)
        G(Begin)(GL_POINTS);
        CHECK(G(GenLists)(1) == 0 && ERR_IN_BEGIN());
        CHECK(G(IsList)(1) == GL_FALSE && ERR_IN_BEGIN());
        G(DeleteLists)(1, 1);
        CHECK(ERR_IN_BEGIN());
        G(NewList)(1, GL_COMPILE);
        CHECK(ERR_IN_BEGIN() && !C->list.compiling);
        G(ListBase)(3);
        CHECK(ERR_IN_BEGIN() && C->list.base == 0);
        G(End)();
        CHECK(G(GetError)() == GL_NO_ERROR);
        /* glNewList's and glEndList's errors */
        G(NewList)(0, GL_COMPILE);
        k = G(GetError)();
        CHECKF(k == GL_INVALID_VALUE, "%x", k);
        G(NewList)(1, GL_FLAT);
        CHECK(G(GetError)() == GL_INVALID_ENUM);
        G(EndList)();
        CHECK(G(GetError)() == GL_INVALID_OPERATION);
        G(NewList)(1, GL_COMPILE);
        G(NewList)(2, GL_COMPILE);
        CHECK(G(GetError)() == GL_INVALID_OPERATION && C->list.index == 1);
        G(EndList)();
        CHECK(G(GetError)() == GL_NO_ERROR && ops_of(1, NULL) == 0 && G(IsList)(1) && !G(IsList)(2));

        /* glListBase and glCallLists' ten types: list k adds k to the red clear value */
        for (k = 1; k <= 0x105; k++) {
            if (k > 8 && k < 0x100) continue;
            G(NewList)(100 + k, GL_COMPILE);
            G(Translatef)((GLfloat)k, 0.0f, 0.0f);
            G(EndList)();
        }
        G(ListBase)(100);
        G(GetIntegerv)(GL_LIST_BASE, iv);
        CHECK(iv[0] == 100);
#define SUM(n_, type, arr, want) do { \
        G(LoadIdentity)(); \
        G(CallLists)(n_, type, arr); \
        CHECKF(C->mv[C->mv_n - 1].m[12] == (GLfloat)(want), #type ": %f", C->mv[C->mv_n - 1].m[12]); \
    } while (0)
        SUM(3, GL_UNSIGNED_BYTE, ub, 6);
        SUM(3, GL_UNSIGNED_SHORT, us, 6);
        SUM(3, GL_UNSIGNED_INT, ui, 6);
        SUM(3, GL_FLOAT, fl, 6);            /* 1, 2.9 -> 2, 3.5 -> 3 */
        SUM(3, GL_2_BYTES, b2, 1 + 2 + 0x104);
        SUM(3, GL_3_BYTES, b3, 1 + 2 + 0x104);
        SUM(3, GL_4_BYTES, b4, 1 + 2 + 0x104);
        G(ListBase)(102);                   /* signed offsets: 101, 102, 103 */
        SUM(3, GL_BYTE, sb, 6);
        SUM(3, GL_SHORT, ss, 6);
        SUM(3, GL_INT, si, 6);
        /* compiled: the names as offsets, the base that of the run */
        G(NewList)(50, GL_COMPILE);
        G(CallLists)(3, GL_BYTE, sb);
        G(CallLists)(2, GL_2_BYTES, b2);
        G(CallLists)(-1, GL_BYTE, sb);
        G(CallLists)(1, GL_DOUBLE, sb);
        G(EndList)();
        p = gl_list_peek(C, 50, 0, &op, &words, NULL, NULL);
        CHECK(p && op == GL_LO_CallLists && words == 4 && p[0] == 3 && p[1] == 0xffffffffu && p[2] == 0 && p[3] == 1);
        CHECK(ops_of(50, NULL) == 4 && G(GetError)() == GL_NO_ERROR);
        G(LoadIdentity)();
        G(CallList)(50);
        CHECK(C->mv[C->mv_n - 1].m[12] == 6.0f + 3.0f + 4.0f);     /* base 102: 101..103, then 103, 104 */
        CHECK(G(GetError)() == GL_INVALID_VALUE);                   /* the first of the two */
        G(ListBase)(100);
        G(LoadIdentity)();
        G(CallList)(50);
        CHECK(C->mv[C->mv_n - 1].m[12] == 0.0f + 1.0f + 1.0f + 2.0f);  /* 99 (none), 100 (none), 101, then 101, 102 */
        CHECK(G(GetError)() == GL_INVALID_VALUE);
        G(ListBase)(0);
    }
    teardown();

    /* ---- nesting, the limit, redefinition, lists inside glBegin/glEnd */
    CHECK(su() == 0);
    {
        /* list k translates by 1 and calls list k + 1: 64 lists run, the 65th is ignored */
        for (k = 1; k <= 70; k++) {
            G(NewList)(k, GL_COMPILE);
            G(Translatef)(1.0f, 0.0f, 0.0f);
            G(CallList)(k + 1);
            G(Translatef)(0.0f, 1.0f, 0.0f);
            G(EndList)();
        }
        F.lines = 0;
        G(LoadIdentity)();
        G(CallList)(1);
        CHECK(C->mv[0].m[12] == 64.0f && C->mv[0].m[13] == 64.0f && C->list.depth == 0);
        CHECK(G(GetError)() == GL_NO_ERROR && F.lines == 1 && strstr(F.last_line, "GL_MAX_LIST_NESTING") != NULL);
        G(LoadIdentity)();
        G(CallList)(8);                     /* 8..70: 63 deep */
        CHECK(C->mv[0].m[12] == 63.0f && F.lines == 1);
        /* a list that calls itself ends at the limit */
        G(NewList)(80, GL_COMPILE_AND_EXECUTE);
        G(Translatef)(1.0f, 0.0f, 0.0f);
        G(CallList)(80);                    /* while it is compiled: no list yet */
        G(EndList)();
        CHECK(C->mv[0].m[12] == 64.0f);
        G(LoadIdentity)();
        G(CallList)(80);
        CHECK(C->mv[0].m[12] == 64.0f && C->list.depth == 0);
        /* the limit as glGet reports it (caps.c limits[], lists/nesting) */
        iv[0] = 0;
        G(GetIntegerv)(GL_MAX_LIST_NESTING, iv);
        CHECK(iv[0] == GL_LIST_NESTING && G(GetError)() == GL_NO_ERROR);
        /* redefinition: the old definition stays until glEndList, and is what the list calls meanwhile */
        G(NewList)(90, GL_COMPILE);
        G(Translatef)(5.0f, 0.0f, 0.0f);
        G(EndList)();
        G(LoadIdentity)();
        G(NewList)(90, GL_COMPILE_AND_EXECUTE);
        G(CallList)(90);                    /* the old one: 5 */
        G(Translatef)(2.0f, 0.0f, 0.0f);
        CHECK(C->mv[0].m[12] == 7.0f);
        G(EndList)();
        G(LoadIdentity)();
        G(CallList)(90);                    /* the new one calls itself: 2 a level, 64 levels */
        CHECK(C->mv[0].m[12] == 128.0f);
        /* a list between glBegin and glEnd supplies vertices; one that holds both draws */
        G(NewList)(91, GL_COMPILE);
        G(Vertex2f)(0.5f, 0.0f);
        G(Color4ub)(1, 2, 3, 4);
        G(Vertex2f)(0.0f, 0.5f);
        G(EndList)();
        G(LoadIdentity)();
        G(Begin)(GL_TRIANGLES);
        G(Vertex2f)(0.0f, 0.0f);
        G(CallList)(91);
        G(End)();
        G(Flush)();
        CHECK(G(GetError)() == GL_NO_ERROR && F.draw.n == 3 && C->color_ub[3] == 4);
        G(NewList)(92, GL_COMPILE);
        G(Begin)(GL_LINES);
        G(Vertex2f)(0.0f, 0.0f);
        G(Vertex2f)(0.5f, 0.5f);
        G(End)();
        G(EndList)();
        CHECK(!C->in_begin);
        G(CallList)(92);
        G(Flush)();
        CHECK(F.draw.n == 2 && F.draw.prim == GL_LINES);
    }
    teardown();

    /* ---- images: unpacked when compiled, with the unpack state of that moment */
    CHECK(su() == 0);
    {
        /* a 3 x 2 RGB image inside rows of 5 pixels, 1 row and 1 pixel skipped, rows aligned to 8 */
        GLubyte src[160], want[18], bits[8];
        GLushort s16[16];
        for (i = 0; i < sizeof src; i++) src[i] = (GLubyte)(i + 1);
        for (i = 0; i < 16; i++) s16[i] = (GLushort)(i * 259u + 7u);
        G(PixelStorei)(GL_UNPACK_ROW_LENGTH, 5);
        G(PixelStorei)(GL_UNPACK_SKIP_ROWS, 1);
        G(PixelStorei)(GL_UNPACK_SKIP_PIXELS, 1);
        G(PixelStorei)(GL_UNPACK_ALIGNMENT, 8);
        G(PixelStorei)(GL_UNPACK_SWAP_BYTES, 1);
        while (G(GetError)() != GL_NO_ERROR) { }
        C->unpack.row_length = 5;           /* until pixel.c keeps them (WP3) */
        C->unpack.skip_rows = 1;
        C->unpack.skip_pixels = 1;
        C->unpack.alignment = 8;
        C->unpack.swap_bytes = GL_TRUE;
        G(NewList)(1, GL_COMPILE);
        G(TexSubImage2D)(GL_TEXTURE_2D, 0, 1, 2, 3, 2, GL_RGB, GL_UNSIGNED_BYTE, src);
        G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGB, 4, 4, 0, GL_RGB, GL_UNSIGNED_BYTE, NULL);
        G(TexImage1D)(GL_TEXTURE_1D, 0, GL_LUMINANCE, 2, 0, GL_LUMINANCE, GL_UNSIGNED_SHORT, s16);
        G(EndList)();
        for (k = 0; k < 2; k++)             /* rows of 16 bytes; row 1 + k from its pixel 1 */
            for (i = 0; i < 9; i++) want[k * 9 + i] = src[(1 + k) * 16 + 3 + i];
        p = gl_list_peek(C, 1, 0, &op, &words, NULL, NULL);
        CHECK(p && op == GL_LO_TexSubImage2D && words == 8 + 1 + 5 && p[2] == 1 && p[3] == 2 && p[4] == 3 && p[5] == 2);
        CHECK(p[8] == 3 && !memcmp(p + 9, want, 18));           /* an image, bytes swapped */
        p = gl_list_peek(C, 1, 1, &op, &words, NULL, NULL);
        CHECK(p && op == GL_LO_TexImage2D && words == 9 && p[8] == 0);         /* no image */
        p = gl_list_peek(C, 1, 2, &op, &words, NULL, NULL);
        /* 16-bit elements under alignment 8: rows of 5 elements padded to 16 bytes; skip 1 row, 1 pixel */
        CHECK(p && op == GL_LO_TexImage1D && words == 7 + 1 + 1 && !memcmp(p + 8, (const GLubyte *)s16 + 16 + 2, 4));
        /* bitmaps: rows of ceil(5 / 64) * 8 bytes; the row starts at bit 1 */
        for (i = 0; i < sizeof src; i++) src[i] = 0;
        src[8] = 0x5a;                      /* row 1 (the first after the skip): 0101 1010 -> bits 1.. : 1011 010 */
        src[16] = 0xff;
        C->unpack.swap_bytes = GL_FALSE;
        G(NewList)(2, GL_COMPILE);
        G(Bitmap)(3, 2, 0.0f, 0.0f, 4.0f, 0.0f, src);
        C->unpack.lsb_first = GL_TRUE;
        G(Bitmap)(3, 2, 0.0f, 0.0f, 4.0f, 0.0f, src);
        G(Bitmap)(0, 0, 0.0f, 0.0f, 4.0f, 0.0f, NULL);
        C->unpack.skip_pixels = 0;
        C->unpack.skip_rows = 0;
        C->unpack.row_length = 0;
        C->unpack.alignment = 4;
        for (i = 0; i < 128; i++) src[i] = (GLubyte)(i ^ 0x55);
        G(PolygonStipple)(src);
        G(EndList)();
        p = gl_list_peek(C, 2, 0, &op, &words, NULL, NULL);
        bits[0] = 0xa0;                     /* 101 */
        bits[1] = 0xe0;                     /* 111 */
        CHECK(p && op == GL_LO_Bitmap && words == 6 + 1 + 1 && p[0] == 3 && p[1] == 2 && p[4] == gl_fui(4.0f));
        CHECK(p[6] == 1 && !memcmp(p + 7, bits, 2));
        p = gl_list_peek(C, 2, 1, &op, &words, NULL, NULL);
        bits[0] = 0x05;                     /* least significant bit first: 0x5a's bits 1..3 are 1, 0, 1 */
        bits[1] = 0x07;
        CHECK(p && p[6] == 5 && !memcmp(p + 7, bits, 2));
        p = gl_list_peek(C, 2, 2, &op, &words, NULL, NULL);
        CHECK(p && op == GL_LO_Bitmap && words == 7 && p[6] == 0);
        p = gl_list_peek(C, 2, 3, &op, &words, NULL, NULL);
        CHECK(p && op == GL_LO_PolygonStipple && words == 1 + 32 && p[0] == 5 && !memcmp(p + 1, src, 128));
        /* the replay reads under the packed state and leaves the context's as it was */
        C->unpack.lsb_first = GL_FALSE;
        C->unpack.row_length = 7;
        C->unpack.alignment = 2;
        G(CallList)(2);
        CHECK(C->unpack.row_length == 7 && C->unpack.alignment == 2 && !C->unpack.lsb_first && !C->unpack.swap_bytes);
        while (G(GetError)() != GL_NO_ERROR) { }
        /* an image that cannot be taken is the command's error when the list runs */
        G(NewList)(3, GL_COMPILE);
        G(DrawPixels)(2, 2, GL_RGB, GL_DOUBLE, src);
        G(DrawPixels)(-1, 2, GL_RGB, GL_UNSIGNED_BYTE, src);
        G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGB, 2, 2, 0, GL_RGB, GL_BITMAP, src);
        G(EndList)();
        CHECK(G(GetError)() == GL_NO_ERROR && ops_of(3, NULL) == 3);
        G(CallList)(3);
        CHECK(G(GetError)() == GL_INVALID_ENUM);
        /* the texture a compiled image makes is the one the commands make (alignment 1 against 4) */
        {
            GLubyte tex[2][64];
            const struct gl_texobj *t;
            u32 ver;
            C->unpack.row_length = 0;
            C->unpack.alignment = 4;
            for (i = 0; i < sizeof tex[0]; i++) tex[0][i] = (GLubyte)(i * 11u);
            G(BindTexture)(GL_TEXTURE_2D, 3);
            G(NewList)(4, GL_COMPILE);
            G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGB, 4, 4, 0, GL_RGB, GL_UNSIGNED_BYTE, tex[0]);
            G(EndList)();
            for (i = 0; i < sizeof tex[0]; i++) tex[0][i] = 0;     /* the list has its copy */
            t = C->bound[0];
            ver = t->version;
            G(PixelStorei)(GL_UNPACK_ALIGNMENT, 1);
            G(CallList)(4);
            k = G(GetError)();
            CHECKF(k == GL_NO_ERROR && t->img[0].w == 4 && t->img[0].h == 4 && t->version != ver, "%x %u %u %u", k,
                   t->img[0].w, t->version, ver);
            CHECK(C->unpack.alignment == 1);
            G(PixelStorei)(GL_UNPACK_ALIGNMENT, 4);
        }
        /* pixel maps and evaluator maps: the values copied, the points out of their strides */
        {
            static const GLfloat pm[3] = { 0.0f, 0.5f, 1.0f };
            static const GLushort pus[3] = { 1, 2, 3 };
            static const GLdouble pts[2 * 5] = { 1, 2, 3, 99, 99, 4, 5, 6, 99, 99 };
            static const GLfloat grid[2 * 3 * 4] = { 1, 2, 77, 77, 3, 4, 77, 77, 5, 6, 77, 77,
                                                      7, 8, 77, 77, 9, 10, 77, 77, 11, 12, 77, 77 };
            GLfloat f[12];
            G(NewList)(5, GL_COMPILE);
            G(PixelMapfv)(GL_PIXEL_MAP_R_TO_R, 3, pm);
            G(PixelMapusv)(GL_PIXEL_MAP_I_TO_I, 3, pus);
            G(PixelMapuiv)(GL_PIXEL_MAP_I_TO_I, -1, NULL);
            G(Map1d)(GL_MAP1_VERTEX_3, 0.0, 2.0, 5, 2, pts);
            G(Map2f)(GL_MAP2_TEXTURE_COORD_2, 0.0f, 1.0f, 12, 2, 0.5f, 1.5f, 4, 3, grid);
            G(Map1f)(GL_MAP2_VERTEX_3, 0.0f, 1.0f, 3, 2, grid);
            G(Map1f)(GL_MAP1_VERTEX_3, 0.0f, 1.0f, 2, 2, grid);
            G(Map1f)(GL_MAP1_VERTEX_3, 0.0f, 1.0f, 3, GL_EVAL_ORDER + 1, grid);
            G(EndList)();
            CHECK(G(GetError)() == GL_NO_ERROR && ops_of(5, NULL) == 8);
            p = gl_list_peek(C, 5, 0, &op, &words, NULL, NULL);
            CHECK(p && op == GL_LO_PixelMapfv && words == 5 && p[1] == 3 && !memcmp(p + 2, pm, sizeof pm));
            p = gl_list_peek(C, 5, 1, &op, &words, NULL, NULL);
            CHECK(p && op == GL_LO_PixelMapusv && words == 4 && !memcmp(p + 2, pus, sizeof pus));
            p = gl_list_peek(C, 5, 3, &op, &words, NULL, NULL);
            CHECK(p && op == GL_LO_Map1f && words == 5 + 6 && p[0] == GL_MAP1_VERTEX_3 && p[2] == gl_fui(2.0f) &&
                  p[3] == 3 && p[4] == 2);
            memcpy(f, p + 5, 6 * sizeof(GLfloat));
            CHECK(f[0] == 1 && f[2] == 3 && f[3] == 4 && f[5] == 6);
            p = gl_list_peek(C, 5, 4, &op, &words, NULL, NULL);
            CHECK(p && op == GL_LO_Map2f && words == 9 + 12 && p[3] == 6 && p[4] == 2 && p[7] == 2 && p[8] == 3 &&
                  p[5] == gl_fui(0.5f));
            memcpy(f, p + 9, 12 * sizeof(GLfloat));
            for (i = 0; i < 12; i++) CHECKF(f[i] == (GLfloat)(i + 1), "point value %u: %f", i, f[i]);
        }
    }
    teardown();

    /* ---- vertex arrays: compiled as glBegin, the elements' values of that moment, glEnd (2.8) */
    CHECK(su() == 0);
    {
        static GLfloat verts[4][2] = { { -0.5f, -0.5f }, { 0.5f, -0.5f }, { 0.5f, 0.5f }, { -0.5f, 0.5f } };
        static const GLubyte cols[4][4] = { { 255, 0, 0, 255 }, { 0, 255, 0, 255 }, { 0, 0, 255, 255 }, { 9, 8, 7, 6 } };
        static const GLushort idx[6] = { 0, 1, 2, 0, 2, 3 };
        float direct[6][16][4];
        G(EnableClientState)(GL_VERTEX_ARRAY);
        G(EnableClientState)(GL_COLOR_ARRAY);
        G(VertexPointer)(2, GL_FLOAT, 0, verts);
        G(ColorPointer)(4, GL_UNSIGNED_BYTE, 0, cols);
        G(DrawElements)(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, idx);
        G(Flush)();
        CHECK(F.draw.n == 6);
        /* the directly drawn vertices as the immediate path would fetch them: by glArrayElement */
        G(Begin)(GL_TRIANGLES);
        for (i = 0; i < 6; i++) G(ArrayElement)(idx[i]);
        G(End)();
        G(Flush)();
        CHECK(F.draw.n == 6);
        memcpy(direct, F.draw.attr, sizeof direct);
        G(NewList)(1, GL_COMPILE);
        G(DrawElements)(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, idx);
        G(EndList)();
        G(NewList)(2, GL_COMPILE);
        G(DrawArrays)(GL_TRIANGLE_FAN, 1, 3);
        G(EndList)();
        G(NewList)(3, GL_COMPILE);
        G(Begin)(GL_TRIANGLES);
        for (i = 0; i < 6; i++) G(ArrayElement)(idx[i]);
        G(ArrayElement)(-1);
        G(End)();
        G(EndList)();
        CHECK(ops_of(1, NULL) == 2 + 12 && ops_of(2, NULL) == 2 + 6 && ops_of(3, NULL) == 2 + 12);
        p = gl_list_peek(C, 1, 1, &op, &words, NULL, NULL);
        CHECK(p && op == GL_LO_Color4f && p[0] == gl_fui(1.0f) && p[1] == gl_fui(0.0f));
        p = gl_list_peek(C, 1, 2, &op, &words, NULL, NULL);
        CHECK(p && op == GL_LO_Vertex4f && p[0] == gl_fui(-0.5f) && p[3] == gl_fui(1.0f));
        verts[0][0] = 9.0f;                 /* the lists have the old values */
        G(DisableClientState)(GL_VERTEX_ARRAY);
        G(DisableClientState)(GL_COLOR_ARRAY);
        for (k = 1; k <= 3; k += 2) {
            fake_log_reset(&F);
            G(CallList)(k);
            G(Flush)();
            CHECKF(G(GetError)() == GL_NO_ERROR && F.draw.n == 6 && F.draw.prim == GL_TRIANGLES &&
                   !memcmp(direct, F.draw.attr, sizeof direct), "list %u", k);
        }
        CHECK(C->color_ub[0] == 9 && C->color_ub[3] == 6);  /* the last element's colour */
        G(CallList)(2);
        G(Flush)();
        CHECK(F.draw.n == 3 && F.draw.prim == GL_TRIANGLE_FAN);
        /* inside glBegin/glEnd an array draw is GL_INVALID_OPERATION and adds nothing */
        G(Begin)(GL_TRIANGLES);
        G(Vertex2f)(0.0f, 0.0f);
        G(CallList)(1);
        CHECK(C->error == GL_INVALID_OPERATION && C->in_begin && C->nv == 1);
        C->error = GL_NO_ERROR;
        G(Vertex2f)(0.5f, 0.0f);
        G(Vertex2f)(0.0f, 0.5f);
        G(End)();
        G(Flush)();
        CHECK(F.draw.n == 3);
        /* errors of the draw come when the list runs; no vertex array: no vertices */
        G(NewList)(4, GL_COMPILE);
        G(DrawArrays)(GL_POLYGON + 1, 0, 3);
        G(DrawArrays)(GL_TRIANGLES, 0, -1);
        G(DrawElements)(GL_TRIANGLES, 3, GL_FLOAT, idx);
        X(DrawRangeElements)(GL_TRIANGLES, 3, 2, 3, GL_UNSIGNED_SHORT, idx);
        G(DrawArrays)(GL_TRIANGLES, 0, 3);
        G(EndList)();
        k = G(GetError)();
        CHECKF(k == GL_NO_ERROR && ops_of(4, NULL) == 4 + 2, "%x %u", k, ops_of(4, NULL));
        k = F.draw.draws;
        G(CallList)(4);
        G(Flush)();
        CHECK(G(GetError)() == GL_INVALID_ENUM && F.draw.draws == k && !C->in_begin);
        /* GL_COMPILE_AND_EXECUTE draws through the arrays at once */
        G(EnableClientState)(GL_VERTEX_ARRAY);
        G(NewList)(5, GL_COMPILE_AND_EXECUTE);
        G(DrawArrays)(GL_TRIANGLES, 1, 3);
        G(EndList)();
        G(Flush)();
        CHECK(F.draw.draws == k + 1 && F.draw.n == 3 && ops_of(5, NULL) == 2 + 3);
        /* GL 1.4's multiple draws: compiled as the draws they make (each
         * range above 0 as glDrawArrays' or glDrawElements'), the errors
         * raised when the list runs (docs/history/plans/gl14-plan.md WP1) */
        {
            static const GLint first[3] = { 1, 0, 0 };
            static const GLsizei count[3] = { 3, 0, -1 }, ecount[2] = { 6, 3 };
            const GLvoid *pi[2];
            pi[0] = idx;
            pi[1] = NULL;
            verts[0][0] = -0.5f;            /* the values the direct draw had */
            G(EnableClientState)(GL_COLOR_ARRAY);
            G(NewList)(6, GL_COMPILE);
            X(MultiDrawArrays)(GL_TRIANGLE_FAN, first, count, 3);
            X(MultiDrawElementsEXT)(GL_TRIANGLES, ecount, GL_UNSIGNED_SHORT, pi, 2);
            G(EndList)();
            CHECKF(G(GetError)() == GL_NO_ERROR && ops_of(6, NULL) == 2 + 6 + 2 + 12 && F.draw.draws == k + 1,
                   "%u nodes", ops_of(6, NULL));
            verts[0][0] = 9.0f;             /* the list has the old values */
            G(DisableClientState)(GL_VERTEX_ARRAY);
            G(DisableClientState)(GL_COLOR_ARRAY);
            G(CallList)(6);
            G(Flush)();
            CHECK(G(GetError)() == GL_NO_ERROR && F.draw.draws == k + 3 && F.draw.n == 6 &&
                  F.draw.prim == GL_TRIANGLES && !memcmp(direct, F.draw.attr, sizeof direct));
            G(NewList)(7, GL_COMPILE);
            X(MultiDrawArrays)(GL_TRIANGLES, first, count, -1);
            X(MultiDrawArraysEXT)(GL_POLYGON + 1, first, count, 1);
            X(MultiDrawElements)(GL_TRIANGLES, ecount, GL_FLOAT, pi, 1);
            G(EndList)();
            CHECK(G(GetError)() == GL_NO_ERROR && ops_of(7, NULL) == 3);
            G(CallList)(7);
            CHECK(G(GetError)() == GL_INVALID_VALUE && G(GetError)() == GL_NO_ERROR);
            G(EnableClientState)(GL_VERTEX_ARRAY);
            G(NewList)(8, GL_COMPILE_AND_EXECUTE);
            X(MultiDrawArrays)(GL_TRIANGLE_FAN, first, count, 3);
            G(EndList)();
            G(Flush)();
            CHECK(F.draw.draws == k + 4 && F.draw.n == 3 && ops_of(8, NULL) == 2 + 3);
        }
    }
    teardown();

    /* ---- sharing (DrvShareLists): one namespace, refused for a context with lists of its own */
    CHECK(su() == 0);
    {
        struct gl_context *c2 = gl_drv_context_create(), *c3 = gl_drv_context_create();
        CHECK(c2 && c3);
        G(NewList)(1, GL_COMPILE);
        G(Translatef)(3.0f, 0.0f, 0.0f);
        G(EndList)();
        CHECK(gl_drv_share(C, c2) == 0 && gl_drv_share(C, c2) == 0);
        gl_drv_make_current(c2, D);
        CHECK(G(IsList)(1) == GL_TRUE && G(GenLists)(1) == 2);
        G(CallList)(1);
        CHECK(c2->mv[0].m[12] == 3.0f);
        G(NewList)(1, GL_COMPILE);          /* redefined in the second context */
        G(Translatef)(4.0f, 0.0f, 0.0f);
        G(EndList)();
        G(ListBase)(7);                     /* the base is each context's own */
        gl_drv_make_current(c3, D);
        G(NewList)(5, GL_COMPILE);
        G(EndList)();
        CHECK(G(IsList)(1) == GL_FALSE && G(IsList)(5) == GL_TRUE);
        F.lines = 0;
        CHECK(gl_drv_share(C, c3) != 0 && F.lines == 1 && strstr(F.last_line, "display lists of its own"));
        CHECK(c3->ns != C->ns);             /* refused before its textures were joined */
        CHECK(gl_drv_share(c3, C) != 0);
        G(DeleteLists)(5, 1);
        CHECK(gl_drv_share(c2, c3) == 0 && G(IsList)(1) == GL_TRUE);
        gl_drv_make_current(C, D);
        CHECK(C->list.base == 0);
        G(CallList)(1);
        CHECK(C->mv[0].m[12] == 4.0f);
        /* the lists live while a context has them */
        gl_drv_make_current(c3, D);
        gl_drv_context_destroy(C);
        gl_drv_context_destroy(c2);
        G(CallList)(1);
        CHECK(c3->mv[0].m[12] == 4.0f && G(IsList)(2) == GL_TRUE);
        C = c3;
    }
    teardown();

    /* ---- memory */
    CHECK(su() == 0);
    {
        static GLuint names[4];
        struct gl_context *c2;
        int before;
        hook_alloc();
        /* a list and its deletion: nothing left */
        G(NewList)(1, GL_COMPILE);
        for (i = 0; i < 5000; i++) G(Vertex2f)(1.0f, 2.0f);
        G(EndList)();
        CHECK(live == 1 + 1 + 5);           /* the name, the body, five chunks; the build is gone */
        G(NewList)(1, GL_COMPILE);          /* redefined: the old body goes */
        G(Translatef)(1.0f, 0.0f, 0.0f);
        G(EndList)();
        CHECK(live == 3);
        CHECK(G(GenLists)(10) == 2 && live == 13);
        G(DeleteLists)(1, 11);
        CHECK(live == 0 && G(GetError)() == GL_NO_ERROR);
        /* no memory for a node: glEndList says GL_OUT_OF_MEMORY and the name keeps its definition */
        G(NewList)(1, GL_COMPILE);
        G(Translatef)(1.0f, 0.0f, 0.0f);
        G(EndList)();
        F.lines = 0;
        G(LoadIdentity)();
        G(NewList)(1, GL_COMPILE_AND_EXECUTE);
        G(Translatef)(2.0f, 0.0f, 0.0f);    /* the first chunk */
        fail_in = 0;
        for (i = 0; i < 100; i++) G(Translatef)(2.0f, 0.0f, 0.0f);     /* executed all the same */
        fail_in = -1;
        G(Translatef)(2.0f, 0.0f, 0.0f);
        CHECK(G(GetError)() == GL_NO_ERROR && C->mv[0].m[12] == 204.0f);
        G(EndList)();
        CHECK(G(GetError)() == GL_OUT_OF_MEMORY && G(GetError)() == GL_NO_ERROR && !C->list.compiling);
        CHECK(F.lines == 2 && live == 3);   /* gl_error's line and list.c's, once a context */
        G(LoadIdentity)();
        G(CallList)(1);
        CHECK(C->mv[0].m[12] == 1.0f);
        /* a new name that cannot be stored is no list */
        G(NewList)(2, GL_COMPILE);
        fail_in = 0;
        G(Translatef)(2.0f, 0.0f, 0.0f);
        fail_in = -1;
        G(EndList)();
        CHECK(G(GetError)() == GL_OUT_OF_MEMORY && G(IsList)(2) == GL_FALSE && live == 3);
        /* no memory for the name at glEndList */
        G(NewList)(2, GL_COMPILE);
        G(Translatef)(2.0f, 0.0f, 0.0f);
        fail_in = 0;
        G(EndList)();
        fail_in = -1;
        CHECK(G(GetError)() == GL_OUT_OF_MEMORY && G(IsList)(2) == GL_FALSE && live == 3 && F.lines == 2);
        /* no memory at glNewList: no list is being compiled */
        for (k = 0; k < 2; k++) {
            fail_in = (int)k;
            G(NewList)(2, GL_COMPILE);
            fail_in = -1;
            CHECK(G(GetError)() == GL_OUT_OF_MEMORY && !C->list.compiling && C->list.build == NULL && live == 3);
            G(EndList)();
            CHECK(G(GetError)() == GL_INVALID_OPERATION);
        }
        /* glGenLists without memory for all its names: none is made */
        fail_in = 3;
        CHECK(G(GenLists)(5) == 0 && G(GetError)() == GL_OUT_OF_MEMORY && live == 3);
        fail_in = -1;
        CHECK(G(GenLists)(5) == 12 && live == 8);      /* after the names it gave before */
        CHECK(G(GenLists)(0x7fffffff) == 0 && G(GetError)() == GL_OUT_OF_MEMORY && live == 8);    /* more than a
                                                                                                    * namespace holds */
        G(DeleteLists)(1, 20);
        CHECK(live == 0);
        /* an array beyond what a node holds: the list is dropped, the array not read */
        G(NewList)(3, GL_COMPILE);
        G(PrioritizeTextures)(0x2000000, names, (const GLclampf *)names);
        G(CallLists)(0x2000000, GL_UNSIGNED_INT, names);
        G(Translatef)(2.0f, 0.0f, 0.0f);
        G(EndList)();
        CHECK(G(GetError)() == GL_OUT_OF_MEMORY && G(IsList)(3) == GL_FALSE && live == 0);
        /* images whose bytes would wrap the product of their sizes in 64 bits (2^24 bytes a row times 2^20 times
         * 2^20; 2^34 times 2^30): beyond what a node holds, the list dropped, nothing read or written */
        G(NewList)(3, GL_COMPILE);
        X(TexImage3D)(GL_TEXTURE_3D, 0, GL_RGBA, 1 << 20, 1 << 20, 1 << 20, 0, GL_RGBA, GL_FLOAT, names);
        G(EndList)();
        CHECK(G(GetError)() == GL_OUT_OF_MEMORY && G(IsList)(3) == GL_FALSE && live == 0);
        G(NewList)(3, GL_COMPILE);
        X(TexSubImage3D)(GL_TEXTURE_3D, 0, 0, 0, 0, 1 << 20, 1 << 20, 1 << 20, GL_RGBA, GL_FLOAT, names);
        G(EndList)();
        CHECK(G(GetError)() == GL_OUT_OF_MEMORY && G(IsList)(3) == GL_FALSE && live == 0);
        G(NewList)(3, GL_COMPILE);
        G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 1 << 30, 1 << 30, 0, GL_RGBA, GL_FLOAT, names);
        G(EndList)();
        CHECK(G(GetError)() == GL_OUT_OF_MEMORY && G(IsList)(3) == GL_FALSE && live == 0);
        /* a context that goes while it compiles, and its lists with it */
        before = live;
        c2 = gl_drv_context_create();
        CHECK(c2 != NULL);
        gl_drv_make_current(c2, D);
        G(NewList)(1, GL_COMPILE);
        G(EndList)();
        G(NewList)(2, GL_COMPILE);
        for (i = 0; i < 100; i++) G(Translatef)(2.0f, 0.0f, 0.0f);
        gl_drv_make_current(C, D);
        gl_drv_context_destroy(c2);
        CHECK(live == before);
        /* no memory for a context (its namespace of lists is one of its allocations): no context, nothing left */
        for (k = 0; k < 64; k++) {
            fail_in = (int)k;
            c2 = gl_drv_context_create();
            fail_in = -1;
            if (c2) break;
            CHECKF(live == before, "allocation %u of a context fails: %d left", k, live - before);
        }
        CHECK(c2 != NULL && k >= 3);
        gl_drv_context_destroy(c2);
        CHECK(live == before);
        unhook_alloc();
    }
    teardown();
    return done("test_gl_list");
}
