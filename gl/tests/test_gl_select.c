/* SPDX-License-Identifier: MIT */
/*
 * test_gl_select.c - selection and feedback (GL 1.1 5.2, 5.3;
 * docs/history/plans/gl11-plan.md WP7) against records computed by hand: a 64 x 48
 * drawable under the identity matrices, so window x = (x + 1) 32, y =
 * (y + 1) 24, z = (z + 1) / 2. Selection: the hit records at the name
 * stack's changes and at glRenderMode, the depths' scale, clipping,
 * culling, the raster position, every primitive type, arrays, lists, the
 * overflow, the errors. Feedback: the five vertex formats, the tokens of
 * every kind, clipping with interpolated and flat colours, culling, the
 * polygon modes with edge flags, the back colour, the stipple's reset,
 * the pixel commands, the overflow, the errors. Nothing reaches the
 * channel in either mode.
 */
#include "gltest.h"

#define W 64
#define H 48
#define GUARD 0xdeadbeefu

static double dabs(double v) { return v < 0 ? -v : v; }
static int near(double a, double b) { return dabs(a - b) <= 1e-4; }

static GLuint sb[256];
static GLfloat fb[512];

static void sel_begin(GLsizei size)
{
    u32 i;
    for (i = 0; i < 256; i++) sb[i] = GUARD;
    G(SelectBuffer)(size, sb);
    CHECK(G(RenderMode)(GL_SELECT) == 0);
}

static void fb_begin(GLsizei size, GLenum type)
{
    u32 i;
    for (i = 0; i < 512; i++) fb[i] = -777.0f;
    G(FeedbackBuffer)(size, type, fb);
    CHECK(G(RenderMode)(GL_FEEDBACK) == 0);
}

static void tri(double x0, double y0, double x1, double y1, double x2, double y2, double z)
{
    G(Begin)(GL_TRIANGLES);
    G(Vertex3f)((GLfloat)x0, (GLfloat)y0, (GLfloat)z);
    G(Vertex3f)((GLfloat)x1, (GLfloat)y1, (GLfloat)z);
    G(Vertex3f)((GLfloat)x2, (GLfloat)y2, (GLfloat)z);
    G(End)();
}

/* a counter-clockwise triangle inside the volume at depth z */
static void ccw(double z) { tri(-0.5, -0.5, 0.5, -0.5, 0.0, 0.5, z); }
static void cw(double z) { tri(-0.5, -0.5, 0.0, 0.5, 0.5, -0.5, z); }

/* ------------------------------------------------------------ selection */

static void test_initial(void)
{
    GLint v[1];
    GLvoid *p = (GLvoid *)sb;
    v[0] = -1;
    G(GetIntegerv)(GL_RENDER_MODE, v);
    CHECK(v[0] == GL_RENDER);
    G(GetIntegerv)(GL_NAME_STACK_DEPTH, v);
    CHECK(v[0] == 0);
    G(GetIntegerv)(GL_SELECTION_BUFFER_SIZE, v);
    CHECK(v[0] == 0);
    G(GetIntegerv)(GL_FEEDBACK_BUFFER_SIZE, v);
    CHECK(v[0] == 0);
    G(GetIntegerv)(GL_FEEDBACK_BUFFER_TYPE, v);
    CHECK(v[0] == GL_2D);
    G(GetPointerv)(GL_SELECTION_BUFFER_POINTER, &p);
    CHECK(p == NULL);
    p = (GLvoid *)sb;
    G(GetPointerv)(GL_FEEDBACK_BUFFER_POINTER, &p);
    CHECK(p == NULL);
    CHECK(G(GetError)() == GL_NO_ERROR);
    /* 5.2, 5.3: no buffer, no mode */
    CHECK(G(RenderMode)(GL_SELECT) == 0);
    CHECK(G(GetError)() == GL_INVALID_OPERATION);
    CHECK(G(RenderMode)(GL_FEEDBACK) == 0);
    CHECK(G(GetError)() == GL_INVALID_OPERATION);
    G(GetIntegerv)(GL_RENDER_MODE, v);
    CHECK(v[0] == GL_RENDER);
    CHECK(G(RenderMode)(GL_RENDER) == 0 && G(GetError)() == GL_NO_ERROR);
    CHECK(G(RenderMode)(0x1c03) == 0 && G(GetError)() == GL_INVALID_ENUM);
}

static void test_select_errors(void)
{
    GLint v[1];
    GLvoid *p = NULL;
    u32 i;
    /* outside selection the name stack's commands are ignored */
    G(InitNames)();
    G(PushName)(5);
    G(LoadName)(6);
    G(PopName)();
    G(GetIntegerv)(GL_NAME_STACK_DEPTH, v);
    CHECK(v[0] == 0 && G(GetError)() == GL_NO_ERROR);
    G(SelectBuffer)(-1, sb);
    CHECK(G(GetError)() == GL_INVALID_VALUE);
    sel_begin(128);
    G(GetIntegerv)(GL_RENDER_MODE, v);
    CHECK(v[0] == GL_SELECT);
    G(GetIntegerv)(GL_SELECTION_BUFFER_SIZE, v);
    CHECK(v[0] == 128);
    G(GetPointerv)(GL_SELECTION_BUFFER_POINTER, &p);
    CHECK(p == (GLvoid *)sb);
    G(SelectBuffer)(32, sb);            /* not while it is in use */
    CHECK(G(GetError)() == GL_INVALID_OPERATION);
    G(GetIntegerv)(GL_SELECTION_BUFFER_SIZE, v);
    CHECK(v[0] == 128);
    G(LoadName)(1);                     /* nothing to replace */
    CHECK(G(GetError)() == GL_INVALID_OPERATION);
    G(PopName)();
    CHECK(G(GetError)() == GL_STACK_UNDERFLOW);
    for (i = 0; i < 64; i++) G(PushName)(i);
    CHECK(G(GetError)() == GL_NO_ERROR);
    G(GetIntegerv)(GL_NAME_STACK_DEPTH, v);
    CHECK(v[0] == 64);
    G(PushName)(64);
    CHECK(G(GetError)() == GL_STACK_OVERFLOW);
    G(GetIntegerv)(GL_NAME_STACK_DEPTH, v);
    CHECK(v[0] == 64);
    /* the whole stack in a record */
    ccw(0.0);
    for (i = 0; i < 64; i++) G(PopName)();
    G(PopName)();
    CHECK(G(GetError)() == GL_STACK_UNDERFLOW);
    /* between glBegin and glEnd (glGetError there answers the same and
     * keeps the flag): each alone, the stack and the mode as they were */
    G(PushName)(77);
    {
        u32 k;
        for (k = 0; k < 6; k++) {
            G(Begin)(GL_POINTS);
            if (k == 0) G(InitNames)();
            else if (k == 1) G(PushName)(1);
            else if (k == 2) G(LoadName)(1);
            else if (k == 3) G(PopName)();
            else if (k == 4) CHECK(G(RenderMode)(GL_RENDER) == 0);
            else G(SelectBuffer)(8, sb);
            G(End)();
            CHECKF(G(GetError)() == GL_INVALID_OPERATION, "call %u", k);
            CHECK(G(GetError)() == GL_NO_ERROR);
        }
    }
    G(GetIntegerv)(GL_NAME_STACK_DEPTH, v);
    CHECK(v[0] == 1);
    G(PopName)();
    G(GetIntegerv)(GL_RENDER_MODE, v);
    CHECK(v[0] == GL_SELECT);
    CHECK(G(RenderMode)(GL_RENDER) == 1);
    CHECK(sb[0] == 64 && sb[1] == 0x80000000u && sb[2] == 0x80000000u);
    for (i = 0; i < 64; i++) CHECKF(sb[3 + i] == i, "name %u is %u", i, sb[3 + i]);
    CHECK(sb[67] == GUARD);
    G(GetIntegerv)(GL_NAME_STACK_DEPTH, v);
    CHECK(v[0] == 0);
    CHECK(G(GetError)() == GL_NO_ERROR);
}

static void test_select_records(void)
{
    GLint v[1];
    u32 draws;
    G(Finish)();
    draws = F.draw.draws;
    sel_begin(64);
    G(InitNames)();
    ccw(0.0);                           /* a hit under the empty stack */
    G(PushName)(7);                     /* record 1: 0 names */
    G(PushName)(9);                     /* no hit since: no record */
    G(Begin)(GL_LINES);                 /* depths 0.25 and 0.75 */
    G(Vertex3f)(-0.5f, 0.0f, -0.5f);
    G(Vertex3f)(0.5f, 0.0f, 0.5f);
    G(End)();
    ccw(0.0);                           /* inside the same record's range */
    G(LoadName)(11);                    /* record 2: 7 9 */
    G(Begin)(GL_POINTS);
    G(Vertex3f)(2.0f, 0.0f, 0.0f);      /* outside: no hit */
    G(End)();
    G(PopName)();                       /* no record */
    G(Begin)(GL_POINTS);
    G(Vertex3f)(0.0f, 0.0f, -1.0f);     /* on the near plane: depth 0 */
    G(Vertex3f)(0.0f, 0.0f, 1.0f);      /* on the far plane: depth 1 */
    G(End)();
    G(GetIntegerv)(GL_NAME_STACK_DEPTH, v);
    CHECK(v[0] == 1);
    CHECK(G(RenderMode)(GL_RENDER) == 3);   /* record 3: 7 */
    CHECK(sb[0] == 0 && sb[1] == 0x80000000u && sb[2] == 0x80000000u);
    CHECK(sb[3] == 2 && sb[4] == 0x40000000u && sb[5] == 0xbfffffffu && sb[6] == 7 && sb[7] == 9);
    CHECK(sb[8] == 1 && sb[9] == 0 && sb[10] == 0xffffffffu && sb[11] == 7);
    CHECK(sb[12] == GUARD);
    G(Finish)();
    CHECK(F.draw.draws == draws);       /* nothing was drawn */
    /* the mode again: the counts start anew, the stack is empty */
    sel_begin(64);
    G(GetIntegerv)(GL_NAME_STACK_DEPTH, v);
    CHECK(v[0] == 0);
    CHECK(G(RenderMode)(GL_RENDER) == 0);
    CHECK(sb[0] == GUARD);
    /* the depth range is the window's */
    G(DepthRange)(0.25, 0.5);
    sel_begin(64);
    G(PushName)(1);
    ccw(-1.0);
    ccw(1.0);
    CHECK(G(RenderMode)(GL_RENDER) == 1);
    CHECK(sb[0] == 1 && sb[1] == 0x40000000u && sb[2] == 0x80000000u && sb[3] == 1);
    G(DepthRange)(0.0, 1.0);
    CHECK(G(GetError)() == GL_NO_ERROR);
}

static void test_select_clip_cull(void)
{
    static const GLdouble plane[4] = { -1.0, 0.0, 0.0, 0.0 };   /* keeps x <= 0 */
    sel_begin(64);
    G(PushName)(1);
    /* through the near plane: z from -3 to 0.5, cut at -1 (depth 0) */
    G(Begin)(GL_TRIANGLES);
    G(Vertex3f)(-0.5f, -0.5f, -3.0f);
    G(Vertex3f)(0.5f, -0.5f, 0.5f);
    G(Vertex3f)(0.0f, 0.5f, 0.5f);
    G(End)();
    G(LoadName)(2);
    /* a line through the far plane */
    G(Begin)(GL_LINES);
    G(Vertex3f)(0.0f, 0.0f, 0.0f);
    G(Vertex3f)(0.0f, 0.0f, 4.0f);
    G(End)();
    G(LoadName)(3);
    /* outside: a triangle beside the volume, a line past a corner */
    tri(1.5, -0.5, 2.5, -0.5, 2.0, 0.5, 0.0);
    G(Begin)(GL_LINES);
    G(Vertex3f)(1.5f, 0.0f, 0.0f);
    G(Vertex3f)(0.0f, 3.5f, 0.0f);
    G(End)();
    G(LoadName)(4);
    /* a triangle around the whole volume: no vertex inside, a hit */
    tri(-5.0, -5.0, 5.0, -5.0, 0.0, 9.0, 0.5);
    G(LoadName)(5);
    /* culling: the clockwise one is the back face */
    G(Enable)(GL_CULL_FACE);
    cw(0.0);
    G(LoadName)(6);
    ccw(0.0);
    G(LoadName)(7);
    G(CullFace)(GL_FRONT);
    ccw(0.0);
    G(LoadName)(8);
    G(FrontFace)(GL_CW);
    ccw(0.0);                           /* now the back face: kept */
    G(LoadName)(9);
    G(CullFace)(GL_FRONT_AND_BACK);
    ccw(0.0);
    cw(0.0);
    G(Begin)(GL_POINTS);                /* points and lines have no face */
    G(Vertex3f)(0.0f, 0.0f, 0.5f);
    G(End)();
    G(LoadName)(10);
    G(FrontFace)(GL_CCW);
    G(CullFace)(GL_BACK);
    G(Disable)(GL_CULL_FACE);
    /* the polygon mode plays no part: a point-mode polygon with no vertex inside */
    G(PolygonMode)(GL_FRONT_AND_BACK, GL_POINT);
    tri(-5.0, -5.0, 5.0, -5.0, 0.0, 9.0, 0.0);
    G(PolygonMode)(GL_FRONT_AND_BACK, GL_FILL);
    G(LoadName)(11);
    /* a clip plane: the triangle on its far side is no hit, the one it cuts is */
    G(ClipPlane)(GL_CLIP_PLANE0, plane);
    G(Enable)(GL_CLIP_PLANE0);
    tri(0.25, -0.5, 0.75, -0.5, 0.5, 0.5, 0.0);
    G(LoadName)(12);
    tri(-0.5, -0.5, 0.5, -0.5, 0.0, 0.5, -0.5);
    G(Disable)(GL_CLIP_PLANE0);
    CHECK(G(RenderMode)(GL_RENDER) == 8);
    CHECK(sb[0] == 1 && sb[1] == 0 && sb[2] == 0xbfffffffu && sb[3] == 1);
    CHECK(sb[4] == 1 && sb[5] == 0x80000000u && sb[6] == 0xffffffffu && sb[7] == 2);
    CHECK(sb[8] == 1 && sb[9] == 0xbfffffffu && sb[10] == 0xbfffffffu && sb[11] == 4);
    CHECK(sb[12] == 1 && sb[13] == 0x80000000u && sb[14] == 0x80000000u && sb[15] == 6);
    CHECK(sb[16] == 1 && sb[17] == 0x80000000u && sb[18] == 0x80000000u && sb[19] == 8);
    CHECK(sb[20] == 1 && sb[21] == 0xbfffffffu && sb[22] == 0xbfffffffu && sb[23] == 9);
    CHECK(sb[24] == 1 && sb[25] == 0x80000000u && sb[26] == 0x80000000u && sb[27] == 10);
    CHECK(sb[28] == 1 && sb[29] == 0x40000000u && sb[30] == 0x40000000u && sb[31] == 12);
    CHECK(sb[32] == GUARD);
    CHECK(G(GetError)() == GL_NO_ERROR);
}

/* every type's primitives, glRect, arrays, the raster position, lists */
static void test_select_sources(void)
{
    static const GLfloat xy[8][2] = { { -0.5f, -0.5f }, { -0.5f, 0.5f }, { -0.25f, -0.5f }, { -0.25f, 0.5f },
                                      { 0.0f, -0.5f },  { 0.0f, 0.5f },  { 0.25f, -0.5f },  { 0.25f, 0.5f } };
    static const GLfloat arr[4][3] = { { -0.5f, -0.5f, 0.5f }, { 0.5f, -0.5f, 0.5f }, { 0.5f, 0.5f, 0.5f },
                                       { -0.5f, 0.5f, 0.0f } };
    static const GLushort ix[3] = { 0, 1, 2 };
    static const GLubyte bits[4] = { 0xff, 0xff, 0xff, 0xff };
    GLuint p, i, n = 0;
    sel_begin(256);
    G(PushName)(100);
    for (p = GL_POINTS; p <= GL_POLYGON; p++) {
        G(LoadName)(p);
        G(Begin)(p);
        for (i = 0; i < 8; i++) G(Vertex3f)(xy[i][0], xy[i][1], -0.5f);
        G(End)();
        G(LoadName)(100 + p);           /* the same far outside: nothing */
        G(Begin)(p);
        for (i = 0; i < 8; i++) G(Vertex3f)(xy[i][0] + 5.0f, xy[i][1], -0.5f);
        G(End)();
    }
    G(LoadName)(20);
    G(Rectf)(-0.5f, -0.5f, 0.5f, 0.5f);
    G(LoadName)(21);
    G(EnableClientState)(GL_VERTEX_ARRAY);
    G(VertexPointer)(3, GL_FLOAT, 0, arr);
    G(DrawArrays)(GL_QUADS, 0, 4);      /* depths 0.75 and 0.5 */
    G(LoadName)(22);
    G(DrawElements)(GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, ix);    /* 0.75 only */
    G(LoadName)(23);
    G(Begin)(GL_POINTS);
    G(ArrayElement)(3);
    G(End)();
    G(DisableClientState)(GL_VERTEX_ARRAY);
    G(LoadName)(24);
    G(DrawArrays)(GL_QUADS, 0, 4);      /* no vertex array: nothing */
    G(LoadName)(25);
    G(RasterPos3f)(0.0f, 0.0f, 0.5f);   /* a valid position: a hit */
    G(LoadName)(26);
    G(RasterPos3f)(3.0f, 0.0f, 0.5f);   /* an invalid one: none */
    G(LoadName)(27);
    G(RasterPos3f)(0.0f, 0.0f, 0.0f);
    G(LoadName)(28);
    G(Bitmap)(8, 4, 0.0f, 0.0f, 0.0f, 0.0f, bits);      /* the pixel commands are no hits */
    G(DrawPixels)(1, 1, GL_RGBA, GL_UNSIGNED_BYTE, bits);
    G(CopyPixels)(0, 0, 1, 1, GL_COLOR);
    G(LoadName)(29);
    /* names from a list */
    G(NewList)(5, GL_COMPILE);
    G(PushName)(30);
    ccw(0.0);
    G(LoadName)(31);
    cw(0.5);
    G(PopName)();
    G(EndList)();
    G(CallList)(5);
    G(DeleteLists)(5, 1);
    CHECK(G(RenderMode)(GL_RENDER) == 18);
    for (p = GL_POINTS; p <= GL_POLYGON; p++, n += 4)
        CHECKF(sb[n] == 1 && sb[n + 1] == 0x40000000u && sb[n + 2] == 0x40000000u && sb[n + 3] == p, "prim %u", p);
    CHECK(sb[n] == 1 && sb[n + 1] == 0x80000000u && sb[n + 2] == 0x80000000u && sb[n + 3] == 20);
    n += 4;
    CHECK(sb[n] == 1 && sb[n + 1] == 0x80000000u && sb[n + 2] == 0xbfffffffu && sb[n + 3] == 21);
    n += 4;
    CHECK(sb[n] == 1 && sb[n + 1] == 0xbfffffffu && sb[n + 2] == 0xbfffffffu && sb[n + 3] == 22);
    n += 4;
    CHECK(sb[n] == 1 && sb[n + 1] == 0x80000000u && sb[n + 2] == 0x80000000u && sb[n + 3] == 23);
    n += 4;
    CHECK(sb[n] == 1 && sb[n + 1] == 0xbfffffffu && sb[n + 2] == 0xbfffffffu && sb[n + 3] == 25);
    n += 4;
    CHECK(sb[n] == 1 && sb[n + 1] == 0x80000000u && sb[n + 2] == 0x80000000u && sb[n + 3] == 27);
    n += 4;
    CHECK(sb[n] == 2 && sb[n + 1] == 0x80000000u && sb[n + 2] == 0x80000000u && sb[n + 3] == 29 && sb[n + 4] == 30);
    n += 5;
    CHECK(sb[n] == 2 && sb[n + 1] == 0xbfffffffu && sb[n + 2] == 0xbfffffffu && sb[n + 3] == 29 && sb[n + 4] == 31);
    n += 5;
    CHECK(sb[n] == GUARD);
    CHECK(G(GetError)() == GL_NO_ERROR);
}

static void test_select_overflow(void)
{
    sel_begin(5);
    G(PushName)(1);
    ccw(0.0);
    G(LoadName)(2);
    ccw(0.5);
    G(LoadName)(3);
    ccw(0.5);
    CHECK(G(RenderMode)(GL_RENDER) == -1);
    CHECK(sb[0] == 1 && sb[1] == 0x80000000u && sb[2] == 0x80000000u && sb[3] == 1);
    CHECK(sb[4] == 1 && sb[5] == GUARD);        /* as much of the second as fits */
    /* the flag does not outlive the mode */
    sel_begin(5);
    G(PushName)(1);
    ccw(0.0);
    CHECK(G(RenderMode)(GL_RENDER) == 1);
    /* a buffer of no words */
    G(SelectBuffer)(0, sb);
    CHECK(G(RenderMode)(GL_SELECT) == 0);
    CHECK(G(GetError)() == GL_INVALID_OPERATION);
    CHECK(G(RenderMode)(GL_RENDER) == 0);
    CHECK(G(GetError)() == GL_NO_ERROR);
}

/* NeHe lesson 32's picking: gluPickMatrix's matrix (a translation and a
 * scale of the pick region onto the viewport) before the projection; the
 * object under the cursor hits, the one beside it does not */
static void test_select_pick(void)
{
    GLint vp[4];
    double px = 16.0, py = 12.0, dx = 2.0, dy = 2.0;    /* the cursor in window coordinates, a 2 x 2 region */
    G(GetIntegerv)(GL_VIEWPORT, vp);
    CHECK(vp[0] == 0 && vp[1] == 0 && vp[2] == W && vp[3] == H);
    sel_begin(64);
    G(InitNames)();
    G(PushName)(0);
    G(MatrixMode)(GL_PROJECTION);
    G(PushMatrix)();
    G(LoadIdentity)();
    G(Translatef)((GLfloat)((vp[2] - 2.0 * (px - vp[0])) / dx), (GLfloat)((vp[3] - 2.0 * (py - vp[1])) / dy), 0.0f);
    G(Scalef)((GLfloat)(vp[2] / dx), (GLfloat)(vp[3] / dy), 1.0f);
    G(Ortho)(0.0, W, 0.0, H, -1.0, 1.0);
    G(MatrixMode)(GL_MODELVIEW);
    G(LoadName)(1);                     /* covers window (10..20, 8..16): under the cursor */
    G(Begin)(GL_QUADS);
    G(Vertex3f)(10.0f, 8.0f, 0.5f);
    G(Vertex3f)(20.0f, 8.0f, 0.5f);
    G(Vertex3f)(20.0f, 16.0f, 0.5f);
    G(Vertex3f)(10.0f, 16.0f, 0.5f);
    G(End)();
    G(LoadName)(2);                     /* (30..40, 8..16): beside it */
    G(Begin)(GL_QUADS);
    G(Vertex3f)(30.0f, 8.0f, 0.0f);
    G(Vertex3f)(40.0f, 8.0f, 0.0f);
    G(Vertex3f)(40.0f, 16.0f, 0.0f);
    G(Vertex3f)(30.0f, 16.0f, 0.0f);
    G(End)();
    G(LoadName)(3);                     /* (0..64, 0..48) further away: under the cursor too */
    G(Rectf)(0.0f, 0.0f, 64.0f, 48.0f);
    G(MatrixMode)(GL_PROJECTION);
    G(PopMatrix)();
    G(MatrixMode)(GL_MODELVIEW);
    CHECK(G(RenderMode)(GL_RENDER) == 2);
    /* glOrtho's z is reversed: object 0.5 is depth 0.25, object 0 depth 0.5 */
    CHECK(sb[0] == 1 && sb[1] == 0x40000000u && sb[2] == 0x40000000u && sb[3] == 1);
    CHECK(sb[4] == 1 && sb[5] == 0x80000000u && sb[6] == 0x80000000u && sb[7] == 3);
    CHECK(sb[8] == GUARD);
    CHECK(G(GetError)() == GL_NO_ERROR);
}

/* ------------------------------------------------------------ feedback */

/* fb[at..] is a vertex of 3D_COLOR: window x, y, z and the colour */
static int vtx3c(u32 at, double x, double y, double z, double r, double g, double b, double a)
{
    return near(fb[at], x) && near(fb[at + 1], y) && near(fb[at + 2], z) && near(fb[at + 3], r) &&
           near(fb[at + 4], g) && near(fb[at + 5], b) && near(fb[at + 6], a);
}

static int vtx2(u32 at, double x, double y) { return near(fb[at], x) && near(fb[at + 1], y); }

static void test_feedback_formats(void)
{
    static const GLenum type[5] = { GL_2D, GL_3D, GL_3D_COLOR, GL_3D_COLOR_TEXTURE, GL_4D_COLOR_TEXTURE };
    static const u32 size[5] = { 2, 3, 7, 11, 12 };
    GLint v[1];
    GLvoid *p = NULL;
    u32 t, k, n;
    for (t = 0; t < 5; t++) {
        fb_begin(64, type[t]);
        G(GetIntegerv)(GL_FEEDBACK_BUFFER_TYPE, v);
        CHECK(v[0] == (GLint)type[t]);
        G(GetIntegerv)(GL_FEEDBACK_BUFFER_SIZE, v);
        CHECK(v[0] == 64);
        G(GetPointerv)(GL_FEEDBACK_BUFFER_POINTER, &p);
        CHECK(p == (GLvoid *)fb);
        G(GetIntegerv)(GL_RENDER_MODE, v);
        CHECK(v[0] == GL_FEEDBACK);
        G(Color4ub)(255, 0, 51, 102);
        G(TexCoord4f)(1.0f, 2.0f, 3.0f, 4.0f);
        G(Begin)(GL_POINTS);
        G(Vertex4f)(1.0f, -1.0f, 0.0f, 2.0f);   /* x / w = 0.5, y / w = -0.5: window (48, 12, 0.5), w 2 */
        G(End)();
        CHECKF(G(RenderMode)(GL_RENDER) == (GLint)(1 + size[t]), "type %u", t);
        CHECK(fb[0] == (GLfloat)GL_POINT_TOKEN && near(fb[1], 48.0) && near(fb[2], 12.0));
        n = 3;
        if (t >= 1) CHECK(near(fb[n++], 0.5));
        if (t == 4) CHECK(near(fb[n++], 2.0));
        if (t >= 2) {
            CHECK(near(fb[n], 1.0) && near(fb[n + 1], 0.0) && near(fb[n + 2], 0.2) && near(fb[n + 3], 0.4));
            n += 4;
        }
        if (t >= 3) {
            for (k = 0; k < 4; k++) CHECKF(fb[n + k] == (GLfloat)(k + 1), "type %u coordinate %u", t, k);
            n += 4;
        }
        CHECK(n == 1 + size[t] && fb[n] == -777.0f);
    }
    G(Color4ub)(255, 255, 255, 255);
    G(TexCoord4f)(0.0f, 0.0f, 0.0f, 1.0f);
    /* the texture matrix and coordinate generation apply (unit 0's) */
    {
        static const GLfloat plane[4] = { 0.0f, 2.0f, 0.0f, 0.25f };
        G(MatrixMode)(GL_TEXTURE);
        G(Scalef)(2.0f, 3.0f, 1.0f);
        G(MatrixMode)(GL_MODELVIEW);
        G(TexGeni)(GL_T, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
        G(TexGenfv)(GL_T, GL_OBJECT_PLANE, plane);
        G(Enable)(GL_TEXTURE_GEN_T);
        fb_begin(64, GL_3D_COLOR_TEXTURE);
        G(TexCoord2f)(0.5f, 9.0f);
        G(Begin)(GL_POINTS);
        G(Vertex3f)(0.0f, 0.5f, 0.0f);
        G(End)();
        CHECK(G(RenderMode)(GL_RENDER) == 12);
        CHECK(near(fb[8], 1.0) && near(fb[9], 3.75) && near(fb[10], 0.0) && near(fb[11], 1.0));
        G(Disable)(GL_TEXTURE_GEN_T);
        G(MatrixMode)(GL_TEXTURE);
        G(LoadIdentity)();
        G(MatrixMode)(GL_MODELVIEW);
        G(TexCoord2f)(0.0f, 0.0f);
    }
    CHECK(G(GetError)() == GL_NO_ERROR);
}

static void test_feedback_lines(void)
{
    u32 draws;
    G(Finish)();
    draws = F.draw.draws;
    fb_begin(256, GL_2D);
    G(Begin)(GL_POINTS);
    G(Vertex2f)(0.0f, 0.0f);
    G(Vertex2f)(1.5f, 0.0f);            /* clipped */
    G(Vertex2f)(-0.5f, 0.5f);
    G(End)();
    G(PassThrough)(42.5f);
    G(Begin)(GL_LINES);
    G(Vertex2f)(-0.5f, 0.0f);
    G(Vertex2f)(0.5f, 0.0f);
    G(Vertex2f)(0.0f, -0.5f);
    G(Vertex2f)(0.0f, 0.5f);
    G(Vertex2f)(0.0f, 0.5f);            /* an odd vertex: ignored */
    G(End)();
    G(Begin)(GL_LINE_STRIP);
    G(Vertex2f)(-0.5f, -0.5f);
    G(Vertex2f)(0.5f, -0.5f);
    G(Vertex2f)(0.5f, 0.5f);
    G(End)();
    G(Begin)(GL_LINE_LOOP);
    G(Vertex2f)(-0.25f, -0.25f);
    G(Vertex2f)(0.25f, -0.25f);
    G(Vertex2f)(0.0f, 0.25f);
    G(End)();
    /* a strip whose first segment is clipped away: the reset is the first segment written */
    G(Begin)(GL_LINE_STRIP);
    G(Vertex2f)(2.0f, 0.0f);
    G(Vertex2f)(3.0f, 0.5f);
    G(Vertex2f)(0.0f, 0.5f);            /* cut at x = 1 */
    G(Vertex2f)(0.0f, 0.0f);
    G(End)();
    CHECK(G(RenderMode)(GL_RENDER) == 6 + 2 + 10 + 10 + 15 + 10);
    CHECK(fb[0] == (GLfloat)GL_POINT_TOKEN && vtx2(1, 32.0, 24.0));
    CHECK(fb[3] == (GLfloat)GL_POINT_TOKEN && vtx2(4, 16.0, 36.0));
    CHECK(fb[6] == (GLfloat)GL_PASS_THROUGH_TOKEN && fb[7] == 42.5f);
    CHECK(fb[8] == (GLfloat)GL_LINE_RESET_TOKEN && vtx2(9, 16.0, 24.0) && vtx2(11, 48.0, 24.0));
    CHECK(fb[13] == (GLfloat)GL_LINE_RESET_TOKEN && vtx2(14, 32.0, 12.0) && vtx2(16, 32.0, 36.0));
    CHECK(fb[18] == (GLfloat)GL_LINE_RESET_TOKEN && vtx2(19, 16.0, 12.0) && vtx2(21, 48.0, 12.0));
    CHECK(fb[23] == (GLfloat)GL_LINE_TOKEN && vtx2(24, 48.0, 12.0) && vtx2(26, 48.0, 36.0));
    CHECK(fb[28] == (GLfloat)GL_LINE_RESET_TOKEN && vtx2(29, 24.0, 18.0) && vtx2(31, 40.0, 18.0));
    CHECK(fb[33] == (GLfloat)GL_LINE_TOKEN && vtx2(34, 40.0, 18.0) && vtx2(36, 32.0, 30.0));
    CHECK(fb[38] == (GLfloat)GL_LINE_TOKEN && vtx2(39, 32.0, 30.0) && vtx2(41, 24.0, 18.0));
    CHECK(fb[43] == (GLfloat)GL_LINE_RESET_TOKEN && vtx2(44, 64.0, 36.0) && vtx2(46, 32.0, 36.0));
    CHECK(fb[48] == (GLfloat)GL_LINE_TOKEN && vtx2(49, 32.0, 36.0) && vtx2(51, 32.0, 24.0));
    CHECK(fb[53] == -777.0f);
    G(Finish)();
    CHECK(F.draw.draws == draws);
    /* a clipped line's colour: interpolated, or the second vertex's under GL_FLAT */
    fb_begin(256, GL_3D_COLOR);
    G(Begin)(GL_LINES);
    G(Color4ub)(255, 0, 0, 255);
    G(Vertex3f)(-3.0f, 0.0f, -0.5f);    /* cut at x = -1: half way */
    G(Color4ub)(0, 0, 255, 255);
    G(Vertex3f)(1.0f, 0.0f, 0.5f);
    G(End)();
    G(ShadeModel)(GL_FLAT);
    G(Begin)(GL_LINE_STRIP);
    G(Color4ub)(255, 0, 0, 255);
    G(Vertex3f)(-3.0f, 0.0f, -0.5f);
    G(Color4ub)(0, 0, 255, 255);
    G(Vertex3f)(1.0f, 0.0f, 0.5f);
    G(Color4ub)(0, 255, 0, 255);
    G(Vertex3f)(0.0f, 0.5f, 0.0f);
    G(End)();
    G(ShadeModel)(GL_SMOOTH);
    G(Color4ub)(255, 255, 255, 255);
    CHECK(G(RenderMode)(GL_RENDER) == 45);
    CHECK(fb[0] == (GLfloat)GL_LINE_RESET_TOKEN && vtx3c(1, 0.0, 24.0, 0.5, 0.5, 0.0, 0.5, 1.0) &&
          vtx3c(8, 64.0, 24.0, 0.75, 0.0, 0.0, 1.0, 1.0));
    CHECK(fb[15] == (GLfloat)GL_LINE_RESET_TOKEN && vtx3c(16, 0.0, 24.0, 0.5, 0.0, 0.0, 1.0, 1.0) &&
          vtx3c(23, 64.0, 24.0, 0.75, 0.0, 0.0, 1.0, 1.0));
    CHECK(fb[30] == (GLfloat)GL_LINE_TOKEN && vtx3c(31, 64.0, 24.0, 0.75, 0.0, 1.0, 0.0, 1.0) &&
          vtx3c(38, 32.0, 36.0, 0.5, 0.0, 1.0, 0.0, 1.0));
    CHECK(G(GetError)() == GL_NO_ERROR);
}

static void colour(u32 i)
{
    static const GLubyte col[5][4] = { { 255, 0, 0, 255 }, { 0, 255, 0, 255 }, { 0, 0, 255, 255 },
                                       { 255, 255, 0, 255 }, { 0, 255, 255, 255 } };
    G(Color4ub)(col[i][0], col[i][1], col[i][2], col[i][3]);
}

static int is_colour(u32 at, u32 i)
{
    static const double col[5][3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, { 1, 1, 0 }, { 0, 1, 1 } };
    return near(fb[at], col[i][0]) && near(fb[at + 1], col[i][1]) && near(fb[at + 2], col[i][2]) &&
           near(fb[at + 3], 1.0);
}

static void test_feedback_polygons(void)
{
    static const GLfloat pent[5][2] = { { -0.5f, -0.5f }, { 0.5f, -0.5f }, { 0.75f, 0.0f }, { 0.0f, 0.5f },
                                        { -0.75f, 0.0f } };
    u32 i, n;
    fb_begin(512, GL_3D_COLOR);
    ccw(0.0);
    G(Begin)(GL_QUADS);
    for (i = 0; i < 4; i++) {
        colour(i);
        G(Vertex3f)(pent[i][0], pent[i][1], 0.5f);
    }
    G(End)();
    G(Begin)(GL_POLYGON);
    for (i = 0; i < 5; i++) {
        colour(i);
        G(Vertex3f)(pent[i][0], pent[i][1], -0.5f);
    }
    G(End)();
    /* a strip's second triangle keeps its facing: vertices 2 1 3 */
    G(Begin)(GL_TRIANGLE_STRIP);
    for (i = 0; i < 4; i++) {
        colour(i);
        G(Vertex3f)(i < 2 ? -0.5f : 0.5f, (i & 1) ? -0.5f : 0.5f, 0.0f);
    }
    G(End)();
    n = 0;
    CHECK(G(RenderMode)(GL_RENDER) == 23 + 30 + 37 + 46);
    CHECK(fb[n] == (GLfloat)GL_POLYGON_TOKEN && fb[n + 1] == 3.0f && vtx3c(n + 2, 16.0, 12.0, 0.5, 1, 1, 1, 1) &&
          vtx3c(n + 9, 48.0, 12.0, 0.5, 1, 1, 1, 1) && vtx3c(n + 16, 32.0, 36.0, 0.5, 1, 1, 1, 1));
    n += 23;
    CHECK(fb[n] == (GLfloat)GL_POLYGON_TOKEN && fb[n + 1] == 4.0f);
    for (i = 0; i < 4; i++)
        CHECKF(vtx3c(n + 2 + 7 * i, (pent[i][0] + 1) * 32, (pent[i][1] + 1) * 24, 0.75, fb[n + 5 + 7 * i],
                     fb[n + 6 + 7 * i], fb[n + 7 + 7 * i], 1) && is_colour(n + 5 + 7 * i, i), "quad vertex %u", i);
    n += 30;
    CHECK(fb[n] == (GLfloat)GL_POLYGON_TOKEN && fb[n + 1] == 5.0f);
    for (i = 0; i < 5; i++)
        CHECKF(vtx2(n + 2 + 7 * i, (pent[i][0] + 1) * 32, (pent[i][1] + 1) * 24) && near(fb[n + 4 + 7 * i], 0.25) &&
               is_colour(n + 5 + 7 * i, i), "polygon vertex %u", i);
    n += 37;
    CHECK(fb[n] == (GLfloat)GL_POLYGON_TOKEN && fb[n + 1] == 3.0f && vtx2(n + 2, 16.0, 36.0) &&
          vtx2(n + 9, 16.0, 12.0) && vtx2(n + 16, 48.0, 36.0) && is_colour(n + 5, 0) && is_colour(n + 12, 1) &&
          is_colour(n + 19, 2));
    n += 23;
    CHECK(fb[n] == (GLfloat)GL_POLYGON_TOKEN && fb[n + 1] == 3.0f && vtx2(n + 2, 48.0, 36.0) &&
          vtx2(n + 9, 16.0, 12.0) && vtx2(n + 16, 48.0, 12.0) && is_colour(n + 5, 2) && is_colour(n + 12, 1) &&
          is_colour(n + 19, 3));
    /* GL_FLAT: the provoking vertices of table 2.9 */
    G(ShadeModel)(GL_FLAT);
    fb_begin(512, GL_3D_COLOR);
    G(Begin)(GL_TRIANGLES);
    for (i = 0; i < 3; i++) {
        colour(i);
        G(Vertex3f)(pent[i][0], pent[i][1], 0.0f);
    }
    G(End)();
    G(Begin)(GL_QUADS);
    for (i = 0; i < 4; i++) {
        colour(i);
        G(Vertex3f)(pent[i][0], pent[i][1], 0.0f);
    }
    G(End)();
    G(Begin)(GL_POLYGON);
    for (i = 0; i < 5; i++) {
        colour(i);
        G(Vertex3f)(pent[i][0], pent[i][1], 0.0f);
    }
    G(End)();
    G(Begin)(GL_TRIANGLE_FAN);
    for (i = 0; i < 4; i++) {
        colour(i);
        G(Vertex3f)(pent[i][0], pent[i][1], 0.0f);
    }
    G(End)();
    G(Begin)(GL_QUAD_STRIP);            /* 0 1 3 2 with vertex 3's colour */
    for (i = 0; i < 4; i++) {
        colour(i + 1);
        G(Vertex3f)(i < 2 ? -0.5f : 0.5f, (i & 1) ? 0.5f : -0.5f, 0.0f);
    }
    G(End)();
    CHECK(G(RenderMode)(GL_RENDER) == 23 + 30 + 37 + 46 + 30);
    for (i = 0; i < 3; i++) CHECK(is_colour(5 + 7 * i, 2));
    for (i = 0; i < 4; i++) CHECK(is_colour(23 + 5 + 7 * i, 3));
    for (i = 0; i < 5; i++) CHECK(is_colour(53 + 5 + 7 * i, 0));
    for (i = 0; i < 3; i++) CHECK(is_colour(90 + 5 + 7 * i, 2) && is_colour(113 + 5 + 7 * i, 3));
    n = 136;
    CHECK(fb[n] == (GLfloat)GL_POLYGON_TOKEN && fb[n + 1] == 4.0f && vtx2(n + 2, 16.0, 12.0) &&
          vtx2(n + 9, 16.0, 36.0) && vtx2(n + 16, 48.0, 36.0) && vtx2(n + 23, 48.0, 12.0));
    for (i = 0; i < 4; i++) CHECK(is_colour(n + 5 + 7 * i, 4));
    G(ShadeModel)(GL_SMOOTH);
    CHECK(G(GetError)() == GL_NO_ERROR);
}

static void test_feedback_clip_cull(void)
{
    u32 i;
    /* a triangle with one vertex left of the volume: A (-3, 0), B (0, -0.5),
     * C (0, 0.5) is cut at x = -1 into AB's point (-1, -1/3), B, C, CA's
     * point (-1, 1/3); the new vertices' colours two thirds of the way
     * from A */
    fb_begin(256, GL_3D_COLOR);
    G(Begin)(GL_TRIANGLES);
    G(Color4ub)(255, 0, 0, 255);
    G(Vertex3f)(-3.0f, 0.0f, -1.0f);
    G(Color4ub)(0, 255, 0, 255);
    G(Vertex3f)(0.0f, -0.5f, 0.5f);
    G(Color4ub)(0, 0, 255, 255);
    G(Vertex3f)(0.0f, 0.5f, 0.5f);
    G(End)();
    G(ShadeModel)(GL_FLAT);
    G(Begin)(GL_TRIANGLES);
    G(Color4ub)(255, 0, 0, 255);
    G(Vertex3f)(-3.0f, 0.0f, -1.0f);
    G(Color4ub)(0, 255, 0, 255);
    G(Vertex3f)(0.0f, -0.5f, 0.5f);
    G(Color4ub)(0, 0, 255, 255);
    G(Vertex3f)(0.0f, 0.5f, 0.5f);
    G(End)();
    G(ShadeModel)(GL_SMOOTH);
    tri(1.5, -0.5, 2.5, -0.5, 2.0, 0.5, 0.0);   /* outside: nothing */
    CHECK(G(RenderMode)(GL_RENDER) == 60);
    CHECK(fb[0] == (GLfloat)GL_POLYGON_TOKEN && fb[1] == 4.0f);
    CHECK(vtx3c(2, 0.0, 16.0, 0.5, 1 / 3.0, 2 / 3.0, 0.0, 1.0));
    CHECK(vtx3c(9, 32.0, 12.0, 0.75, 0.0, 1.0, 0.0, 1.0));
    CHECK(vtx3c(16, 32.0, 36.0, 0.75, 0.0, 0.0, 1.0, 1.0));
    CHECK(vtx3c(23, 0.0, 32.0, 0.5, 1 / 3.0, 0.0, 2 / 3.0, 1.0));
    CHECK(fb[30] == (GLfloat)GL_POLYGON_TOKEN && fb[31] == 4.0f && vtx2(32, 0.0, 16.0) && vtx2(53, 0.0, 32.0));
    for (i = 0; i < 4; i++) CHECK(is_colour(30 + 5 + 7 * i, 2));
    CHECK(fb[60] == -777.0f);
    /* culling */
    G(Enable)(GL_CULL_FACE);
    fb_begin(256, GL_2D);
    cw(0.0);
    G(PassThrough)(1.0f);
    ccw(0.0);
    G(CullFace)(GL_FRONT);
    G(PassThrough)(2.0f);
    ccw(0.0);
    G(PassThrough)(3.0f);
    cw(0.0);
    G(CullFace)(GL_FRONT_AND_BACK);
    G(PassThrough)(4.0f);
    cw(0.0);
    ccw(0.0);
    G(Begin)(GL_POINTS);
    G(Vertex2f)(0.0f, 0.0f);
    G(End)();
    G(CullFace)(GL_BACK);
    G(Disable)(GL_CULL_FACE);
    CHECK(G(RenderMode)(GL_RENDER) == 2 + 8 + 2 + 2 + 8 + 2 + 3);
    CHECK(fb[0] == (GLfloat)GL_PASS_THROUGH_TOKEN && fb[2] == (GLfloat)GL_POLYGON_TOKEN);
    CHECK(fb[10] == (GLfloat)GL_PASS_THROUGH_TOKEN && fb[12] == (GLfloat)GL_PASS_THROUGH_TOKEN && fb[13] == 3.0f);
    CHECK(fb[14] == (GLfloat)GL_POLYGON_TOKEN && fb[22] == (GLfloat)GL_PASS_THROUGH_TOKEN && fb[23] == 4.0f);
    CHECK(fb[24] == (GLfloat)GL_POINT_TOKEN && fb[27] == -777.0f);
    CHECK(G(GetError)() == GL_NO_ERROR);
}

static void test_feedback_modes(void)
{
    static const GLfloat zero[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    static const GLfloat red[4] = { 1.0f, 0.0f, 0.0f, 1.0f }, blue[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
    u32 i;
    /* GL_LINE: the boundary edges, the stipple reset at each polygon */
    G(PolygonMode)(GL_FRONT_AND_BACK, GL_LINE);
    fb_begin(512, GL_2D);
    ccw(0.0);
    G(Begin)(GL_TRIANGLES);             /* the edge from the second vertex is no boundary */
    G(Vertex2f)(-0.5f, -0.5f);
    G(EdgeFlag)(GL_FALSE);
    G(Vertex2f)(0.5f, -0.5f);
    G(EdgeFlag)(GL_TRUE);
    G(Vertex2f)(0.0f, 0.5f);
    G(End)();
    /* a strip's edges are all boundary edges, whatever the flag */
    G(EdgeFlag)(GL_FALSE);
    G(Begin)(GL_TRIANGLE_STRIP);
    G(Vertex2f)(-0.5f, -0.5f);
    G(Vertex2f)(0.5f, -0.5f);
    G(Vertex2f)(0.0f, 0.5f);
    G(End)();
    G(EdgeFlag)(GL_TRUE);
    /* a clipped polygon: the edge along the plane is a boundary edge, the cut edges keep their flags */
    G(Begin)(GL_TRIANGLES);
    G(EdgeFlag)(GL_FALSE);
    G(Vertex2f)(-3.0f, 0.0f);           /* A-B is no boundary: its inside part neither */
    G(EdgeFlag)(GL_TRUE);
    G(Vertex2f)(0.0f, -0.5f);
    G(Vertex2f)(0.0f, 0.5f);
    G(End)();
    CHECK(G(RenderMode)(GL_RENDER) == 15 + 10 + 15 + 15);
    CHECK(fb[0] == (GLfloat)GL_LINE_RESET_TOKEN && vtx2(1, 16.0, 12.0) && vtx2(3, 48.0, 12.0));
    CHECK(fb[5] == (GLfloat)GL_LINE_TOKEN && vtx2(6, 48.0, 12.0) && vtx2(8, 32.0, 36.0));
    CHECK(fb[10] == (GLfloat)GL_LINE_TOKEN && vtx2(11, 32.0, 36.0) && vtx2(13, 16.0, 12.0));
    CHECK(fb[15] == (GLfloat)GL_LINE_RESET_TOKEN && vtx2(16, 16.0, 12.0) && vtx2(18, 48.0, 12.0));
    CHECK(fb[20] == (GLfloat)GL_LINE_TOKEN && vtx2(21, 32.0, 36.0) && vtx2(23, 16.0, 12.0));
    CHECK(fb[25] == (GLfloat)GL_LINE_RESET_TOKEN && fb[30] == (GLfloat)GL_LINE_TOKEN && fb[35] == (GLfloat)GL_LINE_TOKEN);
    /* the cut triangle is AB's point, B, C, CA's point: B-C, C-CA's point, the plane's edge */
    CHECK(fb[40] == (GLfloat)GL_LINE_RESET_TOKEN && vtx2(41, 32.0, 12.0) && vtx2(43, 32.0, 36.0));
    CHECK(fb[45] == (GLfloat)GL_LINE_TOKEN && vtx2(46, 32.0, 36.0) && vtx2(48, 0.0, 32.0));
    CHECK(fb[50] == (GLfloat)GL_LINE_TOKEN && vtx2(51, 0.0, 32.0) && vtx2(53, 0.0, 16.0));
    CHECK(fb[55] == -777.0f);
    /* GL_POINT for back faces only; the flags choose the vertices */
    G(PolygonMode)(GL_FRONT, GL_FILL);
    G(PolygonMode)(GL_BACK, GL_POINT);
    fb_begin(512, GL_2D);
    ccw(0.0);
    G(Begin)(GL_TRIANGLES);
    G(Vertex2f)(-0.5f, -0.5f);
    G(EdgeFlag)(GL_FALSE);
    G(Vertex2f)(0.0f, 0.5f);
    G(EdgeFlag)(GL_TRUE);
    G(Vertex2f)(0.5f, -0.5f);
    G(End)();
    CHECK(G(RenderMode)(GL_RENDER) == 8 + 6);
    CHECK(fb[0] == (GLfloat)GL_POLYGON_TOKEN && fb[1] == 3.0f);
    CHECK(fb[8] == (GLfloat)GL_POINT_TOKEN && vtx2(9, 16.0, 12.0) && fb[11] == (GLfloat)GL_POINT_TOKEN &&
          vtx2(12, 48.0, 12.0));
    G(PolygonMode)(GL_FRONT_AND_BACK, GL_FILL);
    /* the arrays' edge flags */
    {
        static const GLfloat xy[4][2] = { { -0.5f, -0.5f }, { 0.5f, -0.5f }, { 0.5f, 0.5f }, { -0.5f, 0.5f } };
        static const GLboolean ef[4] = { GL_TRUE, GL_FALSE, GL_TRUE, GL_FALSE };
        static const GLfloat col[4][3] = { { 0.125f, 0.25f, 0.5f }, { 0.25f, 0.5f, 0.125f }, { 0.5f, 0.125f, 0.25f },
                                           { 0.75f, 0.75f, 0.75f } };
        G(PolygonMode)(GL_FRONT_AND_BACK, GL_LINE);
        G(EnableClientState)(GL_VERTEX_ARRAY);
        G(EnableClientState)(GL_EDGE_FLAG_ARRAY);
        G(EnableClientState)(GL_COLOR_ARRAY);
        G(VertexPointer)(2, GL_FLOAT, 0, xy);
        G(EdgeFlagPointer)(0, ef);
        G(ColorPointer)(3, GL_FLOAT, 0, col);
        fb_begin(512, GL_3D_COLOR);
        G(DrawArrays)(GL_QUADS, 0, 4);
        CHECK(G(RenderMode)(GL_RENDER) == 30);
        CHECK(fb[0] == (GLfloat)GL_LINE_RESET_TOKEN && vtx3c(1, 16.0, 12.0, 0.5, 0.125, 0.25, 0.5, 1.0) &&
              vtx3c(8, 48.0, 12.0, 0.5, 0.25, 0.5, 0.125, 1.0));
        CHECK(fb[15] == (GLfloat)GL_LINE_TOKEN && vtx3c(16, 48.0, 36.0, 0.5, 0.5, 0.125, 0.25, 1.0) &&
              vtx3c(23, 16.0, 36.0, 0.5, 0.75, 0.75, 0.75, 1.0));
        G(DisableClientState)(GL_VERTEX_ARRAY);
        G(DisableClientState)(GL_EDGE_FLAG_ARRAY);
        G(DisableClientState)(GL_COLOR_ARRAY);
        G(PolygonMode)(GL_FRONT_AND_BACK, GL_FILL);
        G(Color4ub)(255, 255, 255, 255);
    }
    /* two-sided lighting: a back face has the back colour (here the materials' emission) */
    G(LightModelfv)(GL_LIGHT_MODEL_AMBIENT, zero);
    G(LightModeli)(GL_LIGHT_MODEL_TWO_SIDE, 1);
    G(Materialfv)(GL_FRONT, GL_EMISSION, red);
    G(Materialfv)(GL_BACK, GL_EMISSION, blue);
    G(Enable)(GL_LIGHTING);
    fb_begin(512, GL_3D_COLOR);
    ccw(0.0);
    cw(0.0);
    G(Begin)(GL_LINES);                 /* a line has the front colour */
    G(Vertex2f)(0.0f, 0.0f);
    G(Vertex2f)(0.5f, 0.0f);
    G(End)();
    G(PolygonMode)(GL_BACK, GL_LINE);
    cw(0.0);
    G(PolygonMode)(GL_BACK, GL_FILL);
    G(LightModeli)(GL_LIGHT_MODEL_TWO_SIDE, 0);
    cw(0.0);                            /* one-sided: the front colour for both */
    CHECK(G(RenderMode)(GL_RENDER) == 23 + 23 + 15 + 45 + 23);
    for (i = 0; i < 3; i++) CHECK(is_colour(5 + 7 * i, 0) && is_colour(23 + 5 + 7 * i, 2));
    CHECK(fb[46] == (GLfloat)GL_LINE_RESET_TOKEN && is_colour(46 + 4, 0) && is_colour(46 + 11, 0));
    for (i = 0; i < 3; i++) CHECK(is_colour(61 + 15 * i + 4, 2) && is_colour(61 + 15 * i + 11, 2));
    for (i = 0; i < 3; i++) CHECK(is_colour(106 + 5 + 7 * i, 0));
    G(Disable)(GL_LIGHTING);
    G(Materialfv)(GL_FRONT_AND_BACK, GL_EMISSION, zero);
    CHECK(G(GetError)() == GL_NO_ERROR);
}

static void test_feedback_pixels(void)
{
    static const GLubyte bits[4] = { 0xff, 0xff, 0xff, 0xff };
    fb_begin(256, GL_4D_COLOR_TEXTURE);
    G(Color4ub)(0, 255, 0, 255);
    G(TexCoord2f)(0.25f, 0.5f);
    G(RasterPos4f)(1.0f, 0.0f, 0.0f, 2.0f);     /* window (48, 24, 0.5), w 2; itself no token */
    G(Color4ub)(255, 255, 255, 255);
    G(TexCoord2f)(0.0f, 0.0f);
    G(Bitmap)(8, 4, 0.0f, 0.0f, 0.0f, 0.0f, bits);
    G(DrawPixels)(1, 1, GL_RGBA, GL_UNSIGNED_BYTE, bits);
    G(CopyPixels)(0, 0, 1, 1, GL_COLOR);
    G(RasterPos3f)(3.0f, 0.0f, 0.0f);   /* invalid: the commands are ignored */
    G(Bitmap)(8, 4, 0.0f, 0.0f, 0.0f, 0.0f, bits);
    G(DrawPixels)(1, 1, GL_RGBA, GL_UNSIGNED_BYTE, bits);
    G(CopyPixels)(0, 0, 1, 1, GL_COLOR);
    G(RasterPos2f)(0.0f, 0.0f);
    CHECK(G(RenderMode)(GL_RENDER) == 39);
    {
        static const GLenum tok[3] = { GL_BITMAP_TOKEN, GL_DRAW_PIXEL_TOKEN, GL_COPY_PIXEL_TOKEN };
        u32 k;
        for (k = 0; k < 3; k++) {
            const GLfloat *r = fb + 13 * k;
            CHECKF(r[0] == (GLfloat)tok[k] && near(r[1], 48.0) && near(r[2], 24.0) && near(r[3], 0.5) && near(r[4], 2.0) &&
                   near(r[5], 0.0) && near(r[6], 1.0) && near(r[7], 0.0) && near(r[8], 1.0) && near(r[9], 0.25) &&
                   near(r[10], 0.5) && near(r[11], 0.0) && near(r[12], 1.0), "pixel command %u", k);
        }
    }
    CHECK(fb[39] == -777.0f);
    CHECK(G(GetError)() == GL_NO_ERROR);
}

static void test_feedback_overflow_errors(void)
{
    GLint v[1];
    fb_begin(3, GL_3D_COLOR);
    G(Begin)(GL_POINTS);
    G(Vertex2f)(0.0f, 0.0f);
    G(End)();
    CHECK(G(RenderMode)(GL_RENDER) == -1);
    CHECK(fb[0] == (GLfloat)GL_POINT_TOKEN && near(fb[1], 32.0) && near(fb[2], 24.0) && fb[3] == -777.0f);
    fb_begin(3, GL_2D);                 /* the flag does not outlive the mode */
    G(Begin)(GL_POINTS);
    G(Vertex2f)(0.0f, 0.0f);
    G(End)();
    CHECK(G(RenderMode)(GL_RENDER) == 3);
    G(PassThrough)(1.0f);               /* ignored outside feedback */
    CHECK(G(GetError)() == GL_NO_ERROR);
    G(FeedbackBuffer)(-1, GL_2D, fb);
    CHECK(G(GetError)() == GL_INVALID_VALUE);
    G(FeedbackBuffer)(8, GL_POINT_TOKEN, fb);
    CHECK(G(GetError)() == GL_INVALID_ENUM);
    G(GetIntegerv)(GL_FEEDBACK_BUFFER_SIZE, v);
    CHECK(v[0] == 3);
    fb_begin(16, GL_2D);
    G(FeedbackBuffer)(8, GL_3D, fb);    /* not while it is in use */
    CHECK(G(GetError)() == GL_INVALID_OPERATION);
    G(Begin)(GL_POINTS);
    G(PassThrough)(1.0f);
    G(End)();
    CHECK(G(GetError)() == GL_INVALID_OPERATION);
    G(Begin)(GL_POINTS);
    G(FeedbackBuffer)(8, GL_3D, fb);
    G(End)();
    CHECK(G(GetError)() == GL_INVALID_OPERATION);
    CHECK(G(RenderMode)(GL_RENDER) == 0);       /* neither wrote anything */
    /* from feedback straight into selection and back */
    G(SelectBuffer)(16, sb);
    CHECK(G(RenderMode)(GL_SELECT) == 0);
    G(PushName)(3);
    ccw(0.0);
    CHECK(G(RenderMode)(GL_FEEDBACK) == 1);
    ccw(0.0);
    CHECK(G(RenderMode)(GL_RENDER) == 8);
    CHECK(sb[0] == 1 && sb[3] == 3);
    /* a list keeps the pass-through marker */
    G(NewList)(6, GL_COMPILE);
    G(PassThrough)(9.0f);
    G(EndList)();
    fb_begin(16, GL_2D);
    G(CallList)(6);
    CHECK(G(RenderMode)(GL_RENDER) == 2);
    CHECK(fb[0] == (GLfloat)GL_PASS_THROUGH_TOKEN && fb[1] == 9.0f);
    G(DeleteLists)(6, 1);
    /* glRenderMode, glSelectBuffer and glFeedbackBuffer are carried out at once, never compiled (5.4) */
    G(NewList)(6, GL_COMPILE);
    G(FeedbackBuffer)(32, GL_3D, fb);
    CHECK(G(RenderMode)(GL_FEEDBACK) == 0);
    G(EndList)();
    G(GetIntegerv)(GL_RENDER_MODE, v);
    CHECK(v[0] == GL_FEEDBACK);
    G(GetIntegerv)(GL_FEEDBACK_BUFFER_TYPE, v);
    CHECK(v[0] == GL_3D);
    CHECK(G(RenderMode)(GL_RENDER) == 0);
    G(DeleteLists)(6, 1);
    CHECK(G(GetError)() == GL_NO_ERROR);
}

/* glClear in selection and feedback changes no buffer (5.2, 5.3: no
 * fragments are rendered; Mesa's clear.c clears only in GL_RENDER): the
 * colour, depth and stencil read back as they were, the masked stencil's
 * quad is not drawn, no record is written; the errors still apply */
static void test_clear_modes(void)
{
    GLubyte px[4];
    GLfloat z[1];
    GLubyte st[1];
    u32 draws, mode;
    G(ClearColor)(1.0f, 0.0f, 0.0f, 1.0f);
    G(ClearDepth)(0.25);
    G(ClearStencil)(0x5a);
    G(Clear)(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    G(ClearColor)(0.0f, 1.0f, 0.0f, 1.0f);
    G(ClearDepth)(1.0);
    G(ClearStencil)(0xa5);
    for (mode = 0; mode < 2; mode++) {
        if (mode == 0) sel_begin(64);
        else fb_begin(64, GL_3D);
        G(Finish)();
        draws = F.draw.draws;
        G(Clear)(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
        G(StencilMask)(0x0f);           /* the masked stencil clear: a quad in GL_RENDER */
        G(Clear)(GL_STENCIL_BUFFER_BIT);
        G(StencilMask)(0xff);
        G(Clear)(0x80000000u);          /* a bad bit: GL_INVALID_VALUE in every mode */
        CHECK(G(GetError)() == GL_INVALID_VALUE);
        G(Finish)();
        CHECK(F.draw.draws == draws);
        CHECK(G(RenderMode)(GL_RENDER) == 0);
        if (mode == 0) CHECK(sb[0] == GUARD);
        else CHECK(fb[0] == -777.0f);
        G(ReadPixels)(W / 2, H / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
        G(ReadPixels)(W / 2, H / 2, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, z);
        G(ReadPixels)(W / 2, H / 2, 1, 1, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, st);
        CHECKF(px[0] == 255 && px[1] == 0 && px[2] == 0, "mode %u: colour %02x%02x%02x", mode, px[0], px[1], px[2]);
        CHECKF(near(z[0], 0.25), "mode %u: depth %f", mode, (double)z[0]);
        CHECKF(st[0] == 0x5a, "mode %u: stencil %02x", mode, st[0]);
    }
    /* in GL_RENDER again the clear clears */
    G(Clear)(GL_COLOR_BUFFER_BIT);
    G(ReadPixels)(W / 2, H / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    CHECK(px[0] == 0 && px[1] == 255 && px[2] == 0);
    G(ClearColor)(0.0f, 0.0f, 0.0f, 0.0f);
    G(ClearDepth)(1.0);
    G(ClearStencil)(0);
    CHECK(G(GetError)() == GL_NO_ERROR);
}

/* after the modes: a draw reaches the channel again */
static void test_render_again(void)
{
    u32 draws;
    G(Finish)();
    draws = F.draw.draws;
    ccw(0.0);
    G(Finish)();
    CHECK(F.draw.draws == draws + 1);
    CHECK(G(GetError)() == GL_NO_ERROR);
}

/* GL 1.2's separate specular colour (2.13.1): feedback returns the
 * primary colours (5.3), without the specular term, and so does the raster
 * position (2.12; 1.2.1 keeps one raster colour); under GL_SINGLE_COLOR
 * both have it. A directional light along n = (0, 0, 1), shininess 0: the
 * specular term is the material's specular colour, (0.5, 0.25, 0.125) */
static void test_feedback_separate(void)
{
    static const GLfloat zero[4] = { 0, 0, 0, 1 }, dif[4] = { 0.25f, 0.25f, 0, 0.5f };
    static const GLfloat spc[4] = { 0.5f, 0.25f, 0.125f, 1 };
    GLfloat rc[4];
    u32 pass;
    if (!gl_has_sepspec()) return;
    G(LightModelfv)(GL_LIGHT_MODEL_AMBIENT, zero);
    G(Materialfv)(GL_FRONT_AND_BACK, GL_AMBIENT, zero);
    G(Materialfv)(GL_FRONT_AND_BACK, GL_DIFFUSE, dif);
    G(Materialfv)(GL_FRONT_AND_BACK, GL_SPECULAR, spc);
    G(Normal3f)(0, 0, 1);
    G(Enable)(GL_LIGHT0);
    G(Enable)(GL_LIGHTING);
    for (pass = 0; pass < 2; pass++) {
        double r = pass ? 0.25 : 0.75, g = pass ? 0.25 : 0.5, b = pass ? 0.0 : 0.125;
        G(LightModeli)(GL_LIGHT_MODEL_COLOR_CONTROL, pass ? GL_SEPARATE_SPECULAR_COLOR : GL_SINGLE_COLOR);
        fb_begin(512, GL_3D_COLOR);
        ccw(0.0);
        G(ShadeModel)(GL_FLAT);
        ccw(0.0);
        G(ShadeModel)(GL_SMOOTH);
        CHECK(G(RenderMode)(GL_RENDER) == 46);
        CHECKF(fb[0] == (GLfloat)GL_POLYGON_TOKEN && fb[1] == 3.0f && vtx3c(2, 16, 12, 0.5, r, g, b, 0.5) &&
               vtx3c(9, 48, 12, 0.5, r, g, b, 0.5) && vtx3c(16, 32, 36, 0.5, r, g, b, 0.5), "pass %u: smooth", pass);
        CHECKF(fb[23] == (GLfloat)GL_POLYGON_TOKEN && vtx3c(25, 16, 12, 0.5, r, g, b, 0.5) &&
               vtx3c(39, 32, 36, 0.5, r, g, b, 0.5), "pass %u: flat", pass);
        G(RasterPos2f)(0.0f, 0.0f);
        G(GetFloatv)(GL_CURRENT_RASTER_COLOR, rc);
        CHECKF(near(rc[0], r) && near(rc[1], g) && near(rc[2], b) && near(rc[3], 0.5), "pass %u: raster colour", pass);
    }
    G(LightModeli)(GL_LIGHT_MODEL_COLOR_CONTROL, GL_SINGLE_COLOR);
    G(Disable)(GL_LIGHTING);
    G(Disable)(GL_LIGHT0);
    G(Materialfv)(GL_FRONT_AND_BACK, GL_SPECULAR, zero);
    CHECK(G(GetError)() == GL_NO_ERROR);
}

int main(void)
{
    CHECK(setup(W, H, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    test_initial();
    test_select_errors();
    test_select_records();
    test_select_clip_cull();
    test_select_sources();
    test_select_overflow();
    test_select_pick();
    test_feedback_formats();
    test_feedback_lines();
    test_feedback_polygons();
    test_feedback_clip_cull();
    test_feedback_modes();
    test_feedback_pixels();
    test_feedback_overflow_errors();
    test_clear_modes();
    test_render_again();
    teardown();
    setup_opts = GL_OPT_EXT_TEST;       /* GL_EXT_separate_specular_color's pending row, as gl-gpu runs it */
    CHECK(setup(W, H, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    test_feedback_separate();
    teardown();
    return done("test_gl_select");
}
