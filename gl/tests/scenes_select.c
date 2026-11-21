/* SPDX-License-Identifier: MIT */
/*
 * scenes_select.c - the scenes of selection and feedback (GL 1.1 5.2,
 * 5.3; docs/history/plans/gl11-plan.md 5, WP7): groups `select` and `feedback`.
 * Written against the GL API; nothing is drawn, the results are the
 * selection and feedback buffers, judged against records computed from
 * GL's rules.
 *
 * The scenes run under scenes.c's projection (glOrtho(0, w, 0, h, -1, 1)
 * and the identity modelview): object x and y are window x and y, object
 * z is the window depth (1 - z) / 2.
 *
 * Selection: a record is the number of names, the least and the greatest
 * window depth of the hits scaled to 2^32 - 1 (judged within 2^-15: an
 * implementation may take the depths in single floats), and the names.
 * Feedback: GL lets an implementation return a polygon in pieces, so a
 * run of GL_POLYGON_TOKEN records is judged as a whole: every vertex is
 * one of the polygon's (position, colour and coordinates) and the areas
 * add up to the polygon's. The edges and vertices of a polygon under
 * GL_LINE and GL_POINT are judged as a set, GL_LINE_RESET_TOKEN taken
 * for GL_LINE_TOKEN (where the stipple starts again inside a polygon is
 * the implementation's). Lines are judged in order and to the token.
 */
#include "scenes_int.h"

#define SB_MAX 1100
#define FB_MAX 1024
#define GUARD 0xdeadbeefu
#define FGUARD (-777.0f)

static GLuint sbuf[SB_MAX];
static GLfloat fbuf[FB_MAX];

static double dabs(double v) { return v < 0 ? -v : v; }

/* ------------------------------------------------------------ selection helpers */

static void sel_begin(struct gls *e, int size)
{
    int i;
    for (i = 0; i < SB_MAX; i++) sbuf[i] = GUARD;
    e->gl.SelectBuffer(size, sbuf);
    e->gl.RenderMode(GL_SELECT);
}

/* the record's depth of object z */
static double zrec(double z)
{
    return (1.0 - z) * 0.5 * 4294967295.0;
}

static int znear(GLuint got, double want)
{
    return dabs((double)got - want) <= 131072.0;
}

/* the record at sbuf[*at]: n names (the last `given` of them in names[]),
 * depths of object z zmin_obj (the nearer: the greater z) .. zmax_obj */
static void rec(struct gls *e, int *at, int n, double znear_obj, double zfar_obj, const GLuint *names, const char *what)
{
    const GLuint *r = sbuf + *at;
    int ok = *at + 3 + n <= SB_MAX && r[0] == (GLuint)n && znear(r[1], zrec(znear_obj)) && znear(r[2], zrec(zfar_obj)), i;
    for (i = 0; ok && i < n; i++) ok = r[3 + i] == names[i];
    gls_say(e, ok, what, "at %d: %u names, depths %x %x, first name %u (wanted %d names, depths %x %x)", *at, r[0], r[1],
            r[2], n ? r[3] : 0u, n, (unsigned)zrec(znear_obj), (unsigned)zrec(zfar_obj));
    *at += 3 + n;
}

/* glRenderMode(GL_RENDER) gave `hits` records and nothing follows them */
static void sel_end(struct gls *e, int hits, int words, const char *what)
{
    GLint r = e->gl.RenderMode(GL_RENDER);
    gls_say(e, r == hits && sbuf[words] == GUARD, what, "%d hits (wanted %d), word %d is %x", r, hits, words, sbuf[words]);
}

static void tri(struct gls *e, double x0, double y0, double x1, double y1, double x2, double y2, double z)
{
    const struct gls_gl *g = &e->gl;
    g->Begin(GL_TRIANGLES);
    g->Vertex3f((GLfloat)x0, (GLfloat)y0, (GLfloat)z);
    g->Vertex3f((GLfloat)x1, (GLfloat)y1, (GLfloat)z);
    g->Vertex3f((GLfloat)x2, (GLfloat)y2, (GLfloat)z);
    g->End();
}

/* a counter-clockwise and a clockwise triangle inside the window at object z */
static void ccw(struct gls *e, double z) { tri(e, 8, 8, 24, 8, 16, 24, z); }
static void cw(struct gls *e, double z) { tri(e, 8, 8, 16, 24, 24, 8, z); }

/* ------------------------------------------------------------ select */

/* records at the name stack's changes and at glRenderMode, only after a hit */
static void s_hits(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLuint n79[2] = { 7, 9 }, n7[1] = { 7 };
    GLint depth = -1;
    int at = 0;
    sel_begin(e, 64);
    g->InitNames();
    ccw(e, 0.0);                        /* a hit under the empty stack */
    g->PushName(7);                     /* record: no names */
    g->PushName(9);                     /* no hit since: no record */
    g->Begin(GL_LINES);
    g->Vertex3f(8.0f, 8.0f, 0.5f);
    g->Vertex3f(24.0f, 24.0f, -0.5f);
    g->End();
    ccw(e, 0.0);                        /* inside the pending record's range */
    g->LoadName(11);                    /* record: 7 9 */
    g->Begin(GL_POINTS);
    g->Vertex3f(-20.0f, 8.0f, 0.0f);    /* outside: no hit */
    g->End();
    g->PopName();                       /* no record */
    g->Begin(GL_POINTS);
    g->Vertex3f(8.0f, 8.0f, 0.75f);
    g->Vertex3f(9.0f, 8.0f, 0.25f);
    g->End();
    g->GetIntegerv(GL_NAME_STACK_DEPTH, &depth);
    sel_end(e, 3, 12, "three records");
    rec(e, &at, 0, 0.0, 0.0, NULL, "a hit under the empty stack");
    rec(e, &at, 2, 0.5, -0.5, n79, "a line and a triangle under two names");
    rec(e, &at, 1, 0.75, 0.25, n7, "two points, written by glRenderMode");
    gls_say(e, depth == 1, "GL_NAME_STACK_DEPTH", "%d (wanted 1)", depth);
    /* the mode again: nothing is left of the last time */
    sel_begin(e, 64);
    g->GetIntegerv(GL_NAME_STACK_DEPTH, &depth);
    sel_end(e, 0, 0, "the mode entered and left: no record");
    gls_say(e, depth == 0, "the name stack is empty on entry", "%d", depth);
    gls_expect_error(e, GL_NO_ERROR, "no error");
}

/* GL_MAX_NAME_STACK_DEPTH (caps.c's row: select/names): the stack filled
 * to it, its record, overflow, underflow, glLoadName on the empty stack,
 * the commands ignored outside selection */
static void s_names(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLint max = -1, depth = -1, i;
    int ok;
    g->GetIntegerv(GL_MAX_NAME_STACK_DEPTH, &max);
    gls_say(e, g->GetError() == GL_NO_ERROR && max >= 64, "GL_MAX_NAME_STACK_DEPTH", "%d (GL 1.1: at least 64)", max);
    g->InitNames();
    g->PushName(5);
    g->LoadName(6);
    g->PopName();
    g->PopName();
    g->GetIntegerv(GL_NAME_STACK_DEPTH, &depth);
    gls_say(e, g->GetError() == GL_NO_ERROR && depth == 0, "the name stack's commands are ignored outside selection",
            "depth %d", depth);
    if (max < 64 || max > SB_MAX - 16) return;
    sel_begin(e, SB_MAX - 8);
    g->LoadName(1);
    gls_expect_error(e, GL_INVALID_OPERATION, "glLoadName on the empty stack");
    g->PopName();
    gls_expect_error(e, GL_STACK_UNDERFLOW, "glPopName on the empty stack");
    for (i = 0; i < max; i++) g->PushName((GLuint)(1000 + i));
    gls_expect_error(e, GL_NO_ERROR, "pushes up to the maximum");
    g->GetIntegerv(GL_NAME_STACK_DEPTH, &depth);
    gls_say(e, depth == max, "GL_NAME_STACK_DEPTH at the maximum", "%d", depth);
    g->PushName(1);
    gls_expect_error(e, GL_STACK_OVERFLOW, "a push beyond the maximum");
    g->GetIntegerv(GL_NAME_STACK_DEPTH, &depth);
    gls_say(e, depth == max, "GL_NAME_STACK_DEPTH after the overflow", "%d", depth);
    ccw(e, 0.0);
    g->LoadName(77);                    /* the record, then the top replaced */
    ccw(e, 0.5);
    for (i = 0; i < max; i++) g->PopName();
    gls_expect_error(e, GL_NO_ERROR, "pops down to the bottom");
    g->PopName();
    gls_expect_error(e, GL_STACK_UNDERFLOW, "a pop of the empty stack");
    sel_end(e, 2, 2 * (3 + max), "two records of the full stack");
    ok = sbuf[0] == (GLuint)max && znear(sbuf[1], zrec(0.0)) && znear(sbuf[2], zrec(0.0));
    for (i = 0; ok && i < max; i++) ok = sbuf[3 + i] == (GLuint)(1000 + i);
    gls_say(e, ok, "the first record has every name, the bottom one first", "%u names, first %u, last %u", sbuf[0],
            sbuf[3], sbuf[2 + max]);
    ok = sbuf[3 + max] == (GLuint)max && znear(sbuf[4 + max], zrec(0.5)) && sbuf[5 + 2 * max] == 77;
    for (i = 0; ok && i < max - 1; i++) ok = sbuf[6 + max + i] == (GLuint)(1000 + i);
    gls_say(e, ok, "glLoadName replaced the top name", "%u names, last %u", sbuf[3 + max], sbuf[5 + 2 * max]);
}

/* the depths are the window's: the depth range applies, the record has the least and the greatest */
static void s_depth(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLuint n1[1] = { 1 };
    int at = 0;
    sel_begin(e, 64);
    g->PushName(1);
    ccw(e, 0.25);
    ccw(e, -0.75);
    ccw(e, 0.5);
    ccw(e, -0.25);
    g->LoadName(2);
    g->DepthRange(0.25, 0.5);
    ccw(e, 0.5);                        /* window depth 0.25 + 0.25 * 0.25 */
    ccw(e, -0.5);                       /* 0.25 + 0.75 * 0.25 */
    g->DepthRange(0.0, 1.0);
    sel_end(e, 2, 8, "two records");
    rec(e, &at, 1, 0.5, -0.75, n1, "the least and the greatest of four triangles");
    {
        int ok = sbuf[4] == 1 && znear(sbuf[5], 0.3125 * 4294967295.0) && znear(sbuf[6], 0.4375 * 4294967295.0) && sbuf[7] == 2;
        gls_say(e, ok, "under glDepthRange(0.25, 0.5)", "depths %x %x (wanted 50000000 70000000)", sbuf[5], sbuf[6]);
    }
    gls_expect_error(e, GL_NO_ERROR, "no error");
}

/* clipping (2.11): what is left decides the hit and its depths */
static void s_clip(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLuint n1[1] = { 1 }, n2[1] = { 2 }, n4[1] = { 4 }, n6[1] = { 6 }, n7[1] = { 7 };
    GLdouble plane[4];
    double w = e->w, h = e->h;
    int at = 0;
    sel_begin(e, 64);
    g->PushName(1);
    /* a line through the left edge: z 0.75 at x = -w / 2 to -0.25 at x = w / 2, cut at z 0.25 */
    g->Begin(GL_LINES);
    g->Vertex3f((GLfloat)(-w / 2), 8.0f, 0.75f);
    g->Vertex3f((GLfloat)(w / 2), 8.0f, -0.25f);
    g->End();
    g->LoadName(2);
    /* a triangle through the near plane (object z = 1): cut there */
    g->Begin(GL_TRIANGLES);
    g->Vertex3f(8.0f, 8.0f, 3.0f);
    g->Vertex3f(24.0f, 8.0f, -0.5f);
    g->Vertex3f(16.0f, 24.0f, -0.5f);
    g->End();
    g->LoadName(3);
    /* outside: beside the window, behind the far plane, a line past a corner */
    tri(e, -30, 8, -10, 8, -20, 24, 0.0);
    ccw(e, -1.5);
    g->Begin(GL_LINES);
    g->Vertex3f((GLfloat)(-w / 2), (GLfloat)(h / 4), 0.0f);
    g->Vertex3f((GLfloat)(w / 4), (GLfloat)(-h / 2), 0.0f);
    g->End();
    g->Begin(GL_POINTS);
    g->Vertex3f(8.0f, (GLfloat)(h + 5), 0.0f);
    g->Vertex3f(8.0f, 8.0f, 1.5f);
    g->End();
    g->LoadName(4);
    /* a triangle around the whole window: no vertex inside, a hit */
    tri(e, -4 * w, -4 * h, 5 * w, -4 * h, w / 2, 8 * h, 0.5);
    g->LoadName(5);
    /* a clip plane keeping x <= 12: the triangle right of it is no hit, the one it cuts is */
    plane[0] = -1.0;
    plane[1] = 0.0;
    plane[2] = 0.0;
    plane[3] = 12.0;
    g->ClipPlane(GL_CLIP_PLANE0, plane);
    g->Enable(GL_CLIP_PLANE0);
    tri(e, 14, 8, 24, 8, 16, 24, 0.0);
    g->LoadName(6);
    ccw(e, -0.5);
    g->LoadName(7);
    /* cut by the plane: z 0.5 at x = 8 to -0.5 at x = 16, so 0 at x = 12 */
    g->Begin(GL_LINES);
    g->Vertex3f(8.0f, 8.0f, 0.5f);
    g->Vertex3f(16.0f, 8.0f, -0.5f);
    g->End();
    g->Disable(GL_CLIP_PLANE0);
    sel_end(e, 5, 20, "five records");
    rec(e, &at, 1, 0.25, -0.25, n1, "a line cut by the view volume's side");
    rec(e, &at, 1, 1.0, -0.5, n2, "a triangle cut by the near plane");
    rec(e, &at, 1, 0.5, 0.5, n4, "a triangle around the volume (after the primitives outside: no record)");
    rec(e, &at, 1, -0.5, -0.5, n6, "a triangle cut by a clip plane (after the one behind it: no record)");
    rec(e, &at, 1, 0.5, 0.0, n7, "a line cut by a clip plane");
    gls_expect_error(e, GL_NO_ERROR, "no error");
}

/* a culled polygon is no hit (5.2) */
static void s_cull(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLuint n2[1] = { 2 }, n4[1] = { 4 }, n5[1] = { 5 }, n6[1] = { 6 };
    int at = 0;
    sel_begin(e, 64);
    g->PushName(1);
    g->Enable(GL_CULL_FACE);
    cw(e, 0.0);                         /* the back face */
    g->LoadName(2);
    ccw(e, 0.0);
    g->LoadName(3);
    g->CullFace(GL_FRONT);
    ccw(e, 0.0);
    g->LoadName(4);
    g->FrontFace(GL_CW);
    ccw(e, 0.25);                       /* now the back face: kept */
    g->LoadName(5);
    g->CullFace(GL_FRONT_AND_BACK);
    ccw(e, 0.0);
    cw(e, 0.0);
    g->Begin(GL_LINES);                 /* lines and points have no face */
    g->Vertex3f(8.0f, 8.0f, 0.5f);
    g->Vertex3f(24.0f, 8.0f, 0.5f);
    g->End();
    g->LoadName(6);
    g->FrontFace(GL_CCW);
    g->CullFace(GL_BACK);
    g->Disable(GL_CULL_FACE);
    cw(e, -0.25);                       /* not culled any more */
    sel_end(e, 4, 16, "four records");
    rec(e, &at, 1, 0.0, 0.0, n2, "the front face under GL_BACK (the back face before it: no record)");
    rec(e, &at, 1, 0.25, 0.25, n4, "the back face under GL_FRONT, glFrontFace(GL_CW)");
    rec(e, &at, 1, 0.5, 0.5, n5, "a line under GL_FRONT_AND_BACK (both faces: nothing)");
    rec(e, &at, 1, -0.25, -0.25, n6, "culling off");
    gls_expect_error(e, GL_NO_ERROR, "no error");
}

/* 5.2: selection is of the polygon itself, whatever the polygon mode: one
 * drawn as points or lines with no vertex and no edge inside the volume
 * is still a hit */
static void s_polymode(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLuint n1[1] = { 1 }, n2[1] = { 2 };
    double w = e->w, h = e->h;
    int at = 0;
    sel_begin(e, 64);
    g->PushName(1);
    g->PolygonMode(GL_FRONT_AND_BACK, GL_POINT);
    tri(e, -4 * w, -4 * h, 5 * w, -4 * h, w / 2, 8 * h, -0.5);
    g->LoadName(2);
    g->PolygonMode(GL_FRONT_AND_BACK, GL_LINE);
    tri(e, -4 * w, -4 * h, 5 * w, -4 * h, w / 2, 8 * h, 0.5);
    g->PolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    sel_end(e, 2, 8, "two records");
    rec(e, &at, 1, -0.5, -0.5, n1, "a polygon in GL_POINT mode around the volume");
    rec(e, &at, 1, 0.5, 0.5, n2, "a polygon in GL_LINE mode around the volume");
    gls_expect_error(e, GL_NO_ERROR, "no error");
}

/* a record that does not fit: glRenderMode returns -1, the words before the buffer's end are written */
static void s_overflow(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLuint n1[1] = { 1 };
    GLint r;
    int at = 0;
    sel_begin(e, 5);
    g->PushName(1);
    ccw(e, 0.0);
    g->LoadName(2);
    ccw(e, 0.5);
    g->LoadName(3);
    ccw(e, 0.5);
    r = g->RenderMode(GL_RENDER);
    gls_say(e, r == -1, "glRenderMode after an overflow", "%d (wanted -1)", r);
    rec(e, &at, 1, 0.0, 0.0, n1, "the record that fitted");
    gls_say(e, sbuf[5] == GUARD && sbuf[6] == GUARD, "nothing is written past the buffer", "%x %x", sbuf[5], sbuf[6]);
    sel_begin(e, 5);
    g->PushName(1);
    ccw(e, 0.0);
    sel_end(e, 1, 4, "the next time: the overflow is forgotten");
    gls_expect_error(e, GL_NO_ERROR, "no error");
}

/* 5.2: the valid coordinates of glRasterPos are a hit */
static void s_rpos(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLuint n1[1] = { 1 }, n3[1] = { 3 };
    int at = 0;
    sel_begin(e, 64);
    g->PushName(1);
    g->RasterPos3f(8.0f, 8.0f, 0.5f);
    g->LoadName(2);
    g->RasterPos3f(-20.0f, 8.0f, 0.5f);         /* clipped: invalid, no hit */
    g->LoadName(3);
    g->RasterPos3f(8.0f, 8.0f, -0.5f);
    g->RasterPos3f(8.0f, 8.0f, 0.0f);
    g->RasterPos2f(0.0f, 0.0f);
    sel_end(e, 2, 8, "two records");
    rec(e, &at, 1, 0.5, 0.5, n1, "a valid raster position");
    rec(e, &at, 1, 0.0, -0.5, n3, "three positions (after the invalid one: no record)");
    gls_expect_error(e, GL_NO_ERROR, "no error");
}

/* every primitive type, glRect, and the same far outside */
static void s_prims(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLfloat xy[8][2] = { { 8, 8 }, { 8, 24 }, { 12, 8 }, { 12, 24 }, { 16, 8 }, { 16, 24 }, { 20, 8 }, { 20, 24 } };
    GLuint p, name;
    int at = 0, i;
    sel_begin(e, 256);
    g->PushName(100);
    for (p = GL_POINTS; p <= GL_POLYGON; p++) {
        g->LoadName(p);
        g->Begin(p);
        for (i = 0; i < 8; i++) g->Vertex3f(xy[i][0], xy[i][1], 0.5f);
        g->End();
        g->LoadName(100 + p);
        g->Begin(p);
        for (i = 0; i < 8; i++) g->Vertex3f(xy[i][0] - 100.0f, xy[i][1], 0.5f);
        g->End();
    }
    g->LoadName(20);
    g->Rectf(8.0f, 8.0f, 24.0f, 24.0f);
    sel_end(e, 11, 44, "eleven records");
    for (p = GL_POINTS; p <= GL_POLYGON; p++) {
        name = p;
        rec(e, &at, 1, 0.5, 0.5, &name, gls_prim_name(p));
    }
    name = 20;
    rec(e, &at, 1, 0.0, 0.0, &name, "glRect");
    gls_expect_error(e, GL_NO_ERROR, "no error");
}

/* vertex arrays and a display list's names */
static void s_arrays(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLfloat arr[4][3] = { { 8, 8, 0.5f }, { 24, 8, 0.5f }, { 24, 24, 0.5f }, { 8, 24, -0.5f } };
    static const GLushort ix[3] = { 0, 1, 2 };
    static const GLuint n1[1] = { 1 }, n2[1] = { 2 }, n3[1] = { 3 }, n56[2] = { 5, 6 }, n57[2] = { 5, 7 };
    GLuint list;
    int at = 0;
    list = g->GenLists(1);
    g->NewList(list, GL_COMPILE);
    g->PushName(6);
    ccw(e, 0.0);
    g->LoadName(7);
    cw(e, 0.5);
    g->PopName();
    g->EndList();
    sel_begin(e, 64);
    g->PushName(1);
    g->EnableClientState(GL_VERTEX_ARRAY);
    g->VertexPointer(3, GL_FLOAT, 0, arr);
    g->DrawArrays(GL_QUADS, 0, 4);
    g->LoadName(2);
    g->DrawElements(GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, ix);
    g->LoadName(3);
    g->Begin(GL_POINTS);
    g->ArrayElement(3);
    g->End();
    g->DisableClientState(GL_VERTEX_ARRAY);
    g->LoadName(5);
    g->CallList(list);
    sel_end(e, 5, 22, "five records");
    rec(e, &at, 1, 0.5, -0.5, n1, "glDrawArrays");
    rec(e, &at, 1, 0.5, 0.5, n2, "glDrawElements");
    rec(e, &at, 1, -0.5, -0.5, n3, "glArrayElement");
    rec(e, &at, 2, 0.0, 0.0, n56, "a list's glPushName");
    rec(e, &at, 2, 0.5, 0.5, n57, "a list's glLoadName");
    g->DeleteLists(list, 1);
    gls_expect_error(e, GL_NO_ERROR, "no error");
}

/* picking as NeHe's lesson 32 does it: gluPickMatrix's matrix (a
 * translation and a scale of a small region around the cursor onto the
 * viewport) in front of the projection, a name an object, the nearest
 * hit chosen from the records */
static void s_pick(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLint vp[4], hits, best = -1, i;
    GLuint bestz = 0xffffffffu;
    double px = 14.0, py = 12.0, d = 2.0;
    g->GetIntegerv(GL_VIEWPORT, vp);
    sel_begin(e, 64);
    g->InitNames();
    g->PushName(0);
    g->MatrixMode(GL_PROJECTION);
    g->PushMatrix();
    g->LoadIdentity();
    g->Translatef((GLfloat)((vp[2] - 2.0 * (px - vp[0])) / d), (GLfloat)((vp[3] - 2.0 * (py - vp[1])) / d), 0.0f);
    g->Scalef((GLfloat)(vp[2] / d), (GLfloat)(vp[3] / d), 1.0f);
    g->Ortho(0.0, e->w, 0.0, e->h, -1.0, 1.0);
    g->MatrixMode(GL_MODELVIEW);
    g->LoadName(1);                     /* under the cursor, the nearer */
    g->Rectf(10.0f, 8.0f, 20.0f, 16.0f);
    g->LoadName(2);                     /* beside it */
    g->Rectf(30.0f, 8.0f, 40.0f, 16.0f);
    g->LoadName(3);                     /* under the cursor, further away */
    g->Begin(GL_QUADS);
    g->Vertex3f(0.0f, 0.0f, -0.5f);
    g->Vertex3f((GLfloat)e->w, 0.0f, -0.5f);
    g->Vertex3f((GLfloat)e->w, (GLfloat)e->h, -0.5f);
    g->Vertex3f(0.0f, (GLfloat)e->h, -0.5f);
    g->End();
    g->LoadName(4);                     /* a pixel off the region */
    g->Rectf(16.0f, 8.0f, 20.0f, 16.0f);
    g->MatrixMode(GL_PROJECTION);
    g->PopMatrix();
    g->MatrixMode(GL_MODELVIEW);
    hits = g->RenderMode(GL_RENDER);
    for (i = 0; i < hits && i < 8; i++)
        if (sbuf[i * 4] == 1 && sbuf[i * 4 + 1] < bestz) {
            bestz = sbuf[i * 4 + 1];
            best = (GLint)sbuf[i * 4 + 3];
        }
    gls_say(e, hits == 2 && sbuf[3] == 1 && sbuf[7] == 3, "the objects under the cursor", "%d hits, names %u %u", hits,
            sbuf[3], sbuf[7]);
    gls_say(e, best == 1, "the nearest hit", "name %d", best);
    gls_expect_error(e, GL_NO_ERROR, "no error");
}

static void s_select_errors(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLint v = -1, r;
    GLvoid *p = NULL;
    g->SelectBuffer(-1, sbuf);
    gls_expect_error(e, GL_INVALID_VALUE, "glSelectBuffer of a negative size");
    r = g->RenderMode(0x1c03);
    gls_say(e, g->GetError() == GL_INVALID_ENUM && r == 0, "glRenderMode of no mode", "returned %d", r);
    g->GetIntegerv(GL_RENDER_MODE, &v);
    gls_say(e, v == GL_RENDER, "GL_RENDER_MODE", "%x", (unsigned)v);
    g->SelectBuffer(0, sbuf);
    g->RenderMode(GL_SELECT);
    gls_expect_error(e, GL_INVALID_OPERATION, "glRenderMode(GL_SELECT) without a buffer");
    g->RenderMode(GL_RENDER);
    g->GetError();
    sel_begin(e, 32);
    g->GetIntegerv(GL_RENDER_MODE, &v);
    gls_say(e, v == GL_SELECT, "GL_RENDER_MODE in selection", "%x", (unsigned)v);
    g->GetIntegerv(GL_SELECTION_BUFFER_SIZE, &v);
    g->GetPointerv(GL_SELECTION_BUFFER_POINTER, &p);
    gls_say(e, v == 32 && p == (GLvoid *)sbuf, "GL_SELECTION_BUFFER_SIZE and _POINTER", "%d", v);
    g->SelectBuffer(16, sbuf);
    gls_expect_error(e, GL_INVALID_OPERATION, "glSelectBuffer in selection");
    g->GetIntegerv(GL_SELECTION_BUFFER_SIZE, &v);
    gls_say(e, v == 32, "the buffer is kept", "%d", v);
    g->PushName(1);
    g->Begin(GL_POINTS);
    g->PushName(2);
    g->End();
    gls_expect_error(e, GL_INVALID_OPERATION, "glPushName between glBegin and glEnd");
    g->Begin(GL_POINTS);
    g->RenderMode(GL_RENDER);
    g->End();
    gls_expect_error(e, GL_INVALID_OPERATION, "glRenderMode between glBegin and glEnd");
    g->GetIntegerv(GL_NAME_STACK_DEPTH, &v);
    gls_say(e, v == 1, "the stack is as it was", "depth %d", v);
    sel_end(e, 0, 0, "no record");
}

/* ------------------------------------------------------------ feedback helpers */

/* a feedback vertex: window position, clip w, colour, coordinates */
struct fv { double p[4], c[4], t[4]; };

/* what is being read */
struct fbk {
    struct gls *e;
    GLenum type;
    int n, at, bad;
};

static int vsize(GLenum type)
{
    return type == GL_2D ? 2 : type == GL_3D ? 3 : type == GL_3D_COLOR ? 7 : type == GL_3D_COLOR_TEXTURE ? 11 : 12;
}

static void fb_begin(struct gls *e, struct fbk *k, int size, GLenum type)
{
    int i;
    for (i = 0; i < FB_MAX; i++) fbuf[i] = FGUARD;
    e->gl.FeedbackBuffer(size, type, fbuf);
    e->gl.RenderMode(GL_FEEDBACK);
    k->e = e;
    k->type = type;
    k->n = k->at = k->bad = 0;
}

/* glRenderMode(GL_RENDER): the values to read */
static void fb_end(struct fbk *k)
{
    k->n = k->e->gl.RenderMode(GL_RENDER);
    if (k->n < 0 || k->n > FB_MAX) {
        k->n = 0;
        k->bad = 1;
    }
}

/* everything was read and was right; else the buffer goes into the log, in hundredths, eight values a line */
static void fb_done(struct fbk *k, const char *what)
{
    int ok = !k->bad && k->at == k->n && fbuf[k->n] == FGUARD, i;
    gls_say(k->e, ok, what, "%d values, read %d%s", k->n, k->at, k->bad ? ", a wrong one before that" : "");
    for (i = 0; !ok && i < k->n && i < 256; i += 8)
        gls_note(k->e, "  %d: %d %d %d %d %d %d %d %d", i, (int)(fbuf[i] * 100), (int)(fbuf[i + 1] * 100),
                 (int)(fbuf[i + 2] * 100), (int)(fbuf[i + 3] * 100), (int)(fbuf[i + 4] * 100), (int)(fbuf[i + 5] * 100),
                 (int)(fbuf[i + 6] * 100), (int)(fbuf[i + 7] * 100));
}

/* the vertex at fbuf[at] against v, the format's parts */
static int vmatch(const struct fbk *k, int at, const struct fv *v)
{
    const GLfloat *r = fbuf + at;
    int i;
    if (at + vsize(k->type) > k->n) return 0;
    if (dabs(r[0] - v->p[0]) > 0.02 || dabs(r[1] - v->p[1]) > 0.02) return 0;
    if (k->type == GL_2D) return 1;
    if (dabs(r[2] - v->p[2]) > 1e-4) return 0;
    if (k->type == GL_3D) return 1;
    r += 3;
    if (k->type == GL_4D_COLOR_TEXTURE && dabs(*r++ - v->p[3]) > 1e-3) return 0;
    for (i = 0; i < 4; i++)
        if (dabs(r[i] - v->c[i]) > 0.006) return 0;
    if (k->type == GL_3D_COLOR) return 1;
    for (i = 0; i < 4; i++)
        if (dabs(r[4 + i] - v->t[i]) > 1e-3) return 0;
    return 1;
}

static void want_value(struct fbk *k, double v)
{
    if (k->at >= k->n || fbuf[k->at] != (GLfloat)v) k->bad = 1;
    k->at++;
}

static void want_vertex(struct fbk *k, const struct fv *v)
{
    if (!vmatch(k, k->at, v)) k->bad = 1;
    k->at += vsize(k->type);
}

static void want_point(struct fbk *k, const struct fv *v)
{
    want_value(k, GL_POINT_TOKEN);
    want_vertex(k, v);
}

/* token 0: either line token (feedback/reset judges which) */
static void want_line(struct fbk *k, GLenum token, const struct fv *a, const struct fv *b)
{
    if (token) want_value(k, token);
    else if (k->at < k->n && fbuf[k->at] == (GLfloat)GL_LINE_RESET_TOKEN) k->at++;
    else want_value(k, GL_LINE_TOKEN);
    want_vertex(k, a);
    want_vertex(k, b);
}

/* a run of GL_POLYGON_TOKEN records that together are the polygon v[0..n-1] */
static void want_polygon(struct fbk *k, const struct fv *v, int n)
{
    double area = 0.0, got = 0.0;
    int i, j, vs = vsize(k->type), seen = 0;
    for (i = 0; i < n; i++) {
        const double *p = v[i].p, *q = v[(i + 1) % n].p;
        area += p[0] * q[1] - q[0] * p[1];
    }
    while (k->at + 2 <= k->n && fbuf[k->at] == (GLfloat)GL_POLYGON_TOKEN && dabs(got - area) > 0.05 + 1e-3 * dabs(area)) {
        int m = (int)fbuf[k->at + 1];
        const GLfloat *r = fbuf + k->at + 2;
        if (m < 3 || k->at + 2 + m * vs > k->n) break;
        for (i = 0; i < m; i++) {
            const GLfloat *p = r + i * vs, *q = r + ((i + 1) % m) * vs;
            got += (double)p[0] * q[1] - (double)q[0] * p[1];
            for (j = 0; j < n && !vmatch(k, (int)(p - fbuf), &v[j]); j++) { }
            if (j == n) k->bad = 1;
            else seen |= 1 << j;
        }
        k->at += 2 + m * vs;
    }
    if (dabs(got - area) > 0.05 + 1e-3 * dabs(area) || seen != (1 << n) - 1) k->bad = 1;
}

/* m lines that are the segments s[i][0]-s[i][1] in any order and direction, either line token */
static void want_edges(struct fbk *k, struct fv (*s)[2], int m)
{
    int vs = vsize(k->type), i, j, seen = 0;
    for (i = 0; i < m; i++) {
        int a = k->at + 1, b = a + vs;
        if (k->at >= k->n || (fbuf[k->at] != (GLfloat)GL_LINE_TOKEN && fbuf[k->at] != (GLfloat)GL_LINE_RESET_TOKEN)) {
            k->bad = 1;
            return;
        }
        for (j = 0; j < m; j++)
            if (!((seen >> j) & 1) &&
                ((vmatch(k, a, &s[j][0]) && vmatch(k, b, &s[j][1])) || (vmatch(k, a, &s[j][1]) && vmatch(k, b, &s[j][0]))))
                break;
        if (j == m) k->bad = 1;
        else seen |= 1 << j;
        k->at += 1 + 2 * vs;
    }
}

/* m points that are p[] in any order */
static void want_points(struct fbk *k, const struct fv *p, int m)
{
    int vs = vsize(k->type), i, j, seen = 0;
    for (i = 0; i < m; i++) {
        if (k->at >= k->n || fbuf[k->at] != (GLfloat)GL_POINT_TOKEN) {
            k->bad = 1;
            return;
        }
        for (j = 0; j < m; j++)
            if (!((seen >> j) & 1) && vmatch(k, k->at + 1, &p[j])) break;
        if (j == m) k->bad = 1;
        else seen |= 1 << j;
        k->at += 1 + vs;
    }
}

/* the vertex of object (x, y, z) under the scenes' projection, palette colour ci (-1: white) */
static struct fv fvx(double x, double y, double z, int ci)
{
    struct fv v;
    GLubyte b[4];
    int i;
    v.p[0] = x;
    v.p[1] = y;
    v.p[2] = (1.0 - z) * 0.5;
    v.p[3] = 1.0;
    for (i = 0; i < 4; i++) v.c[i] = 1.0;
    if (ci >= 0) gls_colour_of(ci, v.c, b);
    v.t[0] = v.t[1] = v.t[2] = 0.0;
    v.t[3] = 1.0;
    return v;
}

/* a between a and b at t, every part */
static struct fv fmix(const struct fv *a, const struct fv *b, double t)
{
    struct fv v;
    int i;
    for (i = 0; i < 4; i++) {
        v.p[i] = a->p[i] + t * (b->p[i] - a->p[i]);
        v.c[i] = a->c[i] + t * (b->c[i] - a->c[i]);
        v.t[i] = a->t[i] + t * (b->t[i] - a->t[i]);
    }
    return v;
}

static void pcol(struct gls *e, int ci)
{
    double c[4];
    GLubyte b[4];
    gls_colour_of(ci, c, b);
    gls_col(e, b);
}

/* glVertex of object (x, y, z) in palette colour ci */
static void cv(struct gls *e, double x, double y, double z, int ci)
{
    pcol(e, ci);
    e->gl.Vertex3f((GLfloat)x, (GLfloat)y, (GLfloat)z);
}

static void white(struct gls *e)
{
    e->gl.Color4ub(255, 255, 255, 255);
}

/* ------------------------------------------------------------ feedback */

/* the five vertex formats: sizes and contents (table 5.2), the clip w, the coordinates not divided by q */
static void f_formats(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLenum type[5] = { GL_2D, GL_3D, GL_3D_COLOR, GL_3D_COLOR_TEXTURE, GL_4D_COLOR_TEXTURE };
    static const char *const name[5] = { "GL_2D", "GL_3D", "GL_3D_COLOR", "GL_3D_COLOR_TEXTURE", "GL_4D_COLOR_TEXTURE" };
    static const GLfloat plane[4] = { 0.0f, 0.5f, 0.0f, 0.25f }, plane0[4] = { 0.0f, 1.0f, 0.0f, 0.0f };
    struct fbk k;
    struct fv v;
    GLint t, q = -1, size = -1;
    GLvoid *p = NULL;
    for (t = 0; t < 5; t++) {
        fb_begin(e, &k, 64, type[t]);
        g->GetIntegerv(GL_FEEDBACK_BUFFER_TYPE, &q);
        g->GetIntegerv(GL_FEEDBACK_BUFFER_SIZE, &size);
        g->GetPointerv(GL_FEEDBACK_BUFFER_POINTER, &p);
        pcol(e, 3);
        g->TexCoord4f(1.0f, 2.0f, 3.0f, 4.0f);
        g->Begin(GL_POINTS);
        g->Vertex4f(24.0f, 16.0f, 1.0f, 2.0f);  /* window (12, 8), object z 0.5, w 2 */
        g->End();
        fb_end(&k);
        v = fvx(12.0, 8.0, 0.5, 3);
        v.p[3] = 2.0;
        v.t[0] = 1.0;
        v.t[1] = 2.0;
        v.t[2] = 3.0;
        v.t[3] = 4.0;
        want_point(&k, &v);
        gls_say(e, k.n == 1 + vsize(type[t]), name[t], "%d values for a point (wanted %d)", k.n, 1 + vsize(type[t]));
        fb_done(&k, name[t]);
        gls_say(e, q == (GLint)type[t] && size == 64 && p == (GLvoid *)fbuf, "GL_FEEDBACK_BUFFER_TYPE, _SIZE and _POINTER",
                "%x %d", (unsigned)q, size);
    }
    white(e);
    /* the texture matrix and coordinate generation apply */
    g->MatrixMode(GL_TEXTURE);
    g->LoadIdentity();
    g->Scalef(2.0f, 3.0f, 1.0f);
    g->MatrixMode(GL_MODELVIEW);
    g->TexGeni(GL_T, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    g->TexGenfv(GL_T, GL_OBJECT_PLANE, plane);
    g->Enable(GL_TEXTURE_GEN_T);
    {
        /* with a texture on: an implementation may leave out the coordinates nothing samples */
        static const GLubyte texel[4] = { 255, 255, 255, 255 };
        g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, texel);
        g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        g->Enable(GL_TEXTURE_2D);
    }
    fb_begin(e, &k, 64, GL_3D_COLOR_TEXTURE);
    g->TexCoord2f(0.5f, 9.0f);
    g->Begin(GL_POINTS);
    g->Vertex3f(12.0f, 8.0f, 0.0f);
    g->End();
    fb_end(&k);
    v = fvx(12.0, 8.0, 0.0, -1);
    v.t[0] = 1.0;                       /* 0.5 * 2 */
    v.t[1] = 12.75;                     /* (8 * 0.5 + 0.25) * 3 */
    want_point(&k, &v);
    fb_done(&k, "the generated coordinate through the texture matrix");
    g->Disable(GL_TEXTURE_GEN_T);
    g->Disable(GL_TEXTURE_2D);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_LINEAR);
    g->TexGenfv(GL_T, GL_OBJECT_PLANE, plane0);
    g->TexGeni(GL_T, GL_TEXTURE_GEN_MODE, GL_EYE_LINEAR);
    g->MatrixMode(GL_TEXTURE);
    g->LoadIdentity();
    g->MatrixMode(GL_MODELVIEW);
    g->TexCoord4f(0.0f, 0.0f, 0.0f, 1.0f);
    gls_expect_error(e, GL_NO_ERROR, "no error");
}

/* points and lines of every kind: their tokens and vertices in order (which line token: feedback/reset) */
static void f_tokens(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    struct fbk k;
    struct fv a, b, c, d;
    fb_begin(e, &k, 256, GL_3D);
    g->Begin(GL_POINTS);
    g->Vertex3f(8.0f, 8.0f, 0.5f);
    g->Vertex3f(-8.0f, 8.0f, 0.5f);     /* clipped */
    g->Vertex3f(24.0f, 16.0f, -0.5f);
    g->End();
    g->Begin(GL_LINES);
    g->Vertex3f(8.0f, 8.0f, 0.0f);
    g->Vertex3f(24.0f, 8.0f, 0.5f);
    g->Vertex3f(8.0f, 16.0f, 0.0f);
    g->Vertex3f(24.0f, 16.0f, 0.0f);
    g->Vertex3f(8.0f, 24.0f, 0.0f);     /* an odd vertex: ignored */
    g->End();
    g->Begin(GL_LINE_STRIP);
    g->Vertex3f(8.0f, 8.0f, 0.0f);
    g->Vertex3f(24.0f, 8.0f, 0.0f);
    g->Vertex3f(24.0f, 24.0f, 0.0f);
    g->End();
    g->Begin(GL_LINE_LOOP);
    g->Vertex3f(8.0f, 8.0f, 0.0f);
    g->Vertex3f(24.0f, 8.0f, 0.0f);
    g->Vertex3f(16.0f, 24.0f, 0.0f);
    g->End();
    fb_end(&k);
    a = fvx(8, 8, 0.5, -1);
    b = fvx(24, 16, -0.5, -1);
    want_point(&k, &a);
    want_point(&k, &b);
    a = fvx(8, 8, 0, -1);
    b = fvx(24, 8, 0.5, -1);
    want_line(&k, 0, &a, &b);
    a = fvx(8, 16, 0, -1);
    b = fvx(24, 16, 0, -1);
    want_line(&k, 0, &a, &b);
    a = fvx(8, 8, 0, -1);
    b = fvx(24, 8, 0, -1);
    c = fvx(24, 24, 0, -1);
    d = fvx(16, 24, 0, -1);
    want_line(&k, 0, &a, &b);
    want_line(&k, 0, &b, &c);
    want_line(&k, 0, &a, &b);
    want_line(&k, 0, &b, &d);
    want_line(&k, 0, &d, &a);
    gls_say(e, k.n == 8 + 7 * 7, "points, lines, a strip and a loop", "%d values (wanted 57)", k.n);
    fb_done(&k, "their tokens and vertices");
    gls_expect_error(e, GL_NO_ERROR, "no error");
}

/* GL_LINE_RESET_TOKEN where the line stipple starts again (3.4.2): at
 * glBegin and at every segment of GL_LINES; a strip whose first segment
 * is clipped away has it on the first segment written */
static void f_reset(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    struct fbk k;
    struct fv a, b, c, d;
    fb_begin(e, &k, 128, GL_2D);
    g->Begin(GL_LINES);
    g->Vertex2f(8.0f, 8.0f);
    g->Vertex2f(24.0f, 8.0f);
    g->Vertex2f(8.0f, 16.0f);
    g->Vertex2f(24.0f, 16.0f);
    g->End();
    g->Begin(GL_LINE_STRIP);
    g->Vertex2f(8.0f, 8.0f);
    g->Vertex2f(24.0f, 8.0f);
    g->Vertex2f(24.0f, 24.0f);
    g->End();
    g->Begin(GL_LINE_LOOP);
    g->Vertex2f(8.0f, 8.0f);
    g->Vertex2f(24.0f, 8.0f);
    g->Vertex2f(16.0f, 24.0f);
    g->End();
    g->Begin(GL_LINE_STRIP);
    g->Vertex2f(-30.0f, 8.0f);
    g->Vertex2f(-20.0f, 16.0f);
    g->Vertex2f(-10.0f, 8.0f);
    g->Vertex2f(10.0f, 8.0f);           /* cut at x = 0 */
    g->Vertex2f(10.0f, 16.0f);
    g->End();
    fb_end(&k);
    a = fvx(8, 8, 0, -1);
    b = fvx(24, 8, 0, -1);
    want_line(&k, GL_LINE_RESET_TOKEN, &a, &b);
    c = fvx(8, 16, 0, -1);
    d = fvx(24, 16, 0, -1);
    want_line(&k, GL_LINE_RESET_TOKEN, &c, &d);
    c = fvx(24, 24, 0, -1);
    d = fvx(16, 24, 0, -1);
    want_line(&k, GL_LINE_RESET_TOKEN, &a, &b);
    want_line(&k, GL_LINE_TOKEN, &b, &c);
    want_line(&k, GL_LINE_RESET_TOKEN, &a, &b);
    want_line(&k, GL_LINE_TOKEN, &b, &d);
    want_line(&k, GL_LINE_TOKEN, &d, &a);
    a = fvx(0, 8, 0, -1);
    b = fvx(10, 8, 0, -1);
    c = fvx(10, 16, 0, -1);
    want_line(&k, GL_LINE_RESET_TOKEN, &a, &b);
    want_line(&k, GL_LINE_TOKEN, &b, &c);
    fb_done(&k, "independent lines, a strip, a loop, a strip that begins outside");
}

static void f_passthrough(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    struct fbk k;
    struct fv a;
    GLuint list;
    g->PassThrough(5.0f);               /* ignored outside feedback */
    gls_expect_error(e, GL_NO_ERROR, "glPassThrough outside feedback");
    list = g->GenLists(1);
    g->NewList(list, GL_COMPILE);
    g->PassThrough(9.0f);
    g->EndList();
    fb_begin(e, &k, 64, GL_2D);
    g->PassThrough(1.5f);
    g->Begin(GL_POINTS);
    g->Vertex2f(8.0f, 8.0f);
    g->End();
    g->PassThrough(-2.0f);
    g->CallList(list);
    g->Begin(GL_POINTS);
    g->PassThrough(3.0f);
    g->End();
    gls_expect_error(e, GL_INVALID_OPERATION, "glPassThrough between glBegin and glEnd");
    fb_end(&k);
    a = fvx(8, 8, 0, -1);
    want_value(&k, GL_PASS_THROUGH_TOKEN);
    want_value(&k, 1.5);
    want_point(&k, &a);
    want_value(&k, GL_PASS_THROUGH_TOKEN);
    want_value(&k, -2.0);
    want_value(&k, GL_PASS_THROUGH_TOKEN);
    want_value(&k, 9.0);
    fb_done(&k, "the markers between the primitives, one from a list");
    g->DeleteLists(list, 1);
}

static void f_overflow(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    struct fbk k;
    GLint r;
    fb_begin(e, &k, 3, GL_3D);
    g->Begin(GL_POINTS);
    g->Vertex3f(8.0f, 12.0f, 0.0f);
    g->Vertex3f(8.0f, 12.0f, 0.0f);
    g->End();
    r = g->RenderMode(GL_RENDER);
    gls_say(e, r == -1, "glRenderMode after an overflow", "%d (wanted -1)", r);
    gls_say(e, fbuf[0] == (GLfloat)GL_POINT_TOKEN && dabs(fbuf[1] - 8.0) < 0.02 && dabs(fbuf[2] - 12.0) < 0.02,
            "the values that fitted", "token %d", (int)fbuf[0]);
    gls_say(e, fbuf[3] == FGUARD && fbuf[4] == FGUARD, "nothing is written past the buffer", "%d", (int)fbuf[3]);
    fb_begin(e, &k, 3, GL_2D);
    g->Begin(GL_POINTS);
    g->Vertex3f(8.0f, 12.0f, 0.0f);
    g->End();
    r = g->RenderMode(GL_RENDER);
    gls_say(e, r == 3, "the next time: the overflow is forgotten", "%d (wanted 3)", r);
    gls_expect_error(e, GL_NO_ERROR, "no error");
}

/* polygons of every type, their vertices in order where GL has one polygon */
static void f_polygons(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const double xy[5][2] = { { 8, 8 }, { 24, 8 }, { 28, 16 }, { 16, 24 }, { 4, 16 } };
    struct fbk k;
    struct fv v[5], s[4];
    int i;
    for (i = 0; i < 5; i++) v[i] = fvx(xy[i][0], xy[i][1], 0.25, i);
    fb_begin(e, &k, FB_MAX, GL_3D_COLOR);
    g->Begin(GL_TRIANGLES);
    for (i = 0; i < 3; i++) cv(e, xy[i][0], xy[i][1], 0.25, i);
    g->End();
    g->PassThrough(1.0f);
    g->Begin(GL_QUADS);
    for (i = 0; i < 4; i++) cv(e, xy[i][0], xy[i][1], 0.25, i);
    g->End();
    g->PassThrough(2.0f);
    g->Begin(GL_POLYGON);
    for (i = 0; i < 5; i++) cv(e, xy[i][0], xy[i][1], 0.25, i);
    g->End();
    g->PassThrough(3.0f);
    g->Begin(GL_TRIANGLE_FAN);
    for (i = 0; i < 5; i++) cv(e, xy[i][0], xy[i][1], 0.25, i);
    g->End();
    g->PassThrough(4.0f);
    g->Begin(GL_TRIANGLE_STRIP);        /* 0 1 4, then 1 3 4 turned to keep its facing */
    cv(e, xy[0][0], xy[0][1], 0.25, 0);
    cv(e, xy[1][0], xy[1][1], 0.25, 1);
    cv(e, xy[4][0], xy[4][1], 0.25, 4);
    cv(e, xy[3][0], xy[3][1], 0.25, 3);
    g->End();
    g->PassThrough(5.0f);
    g->Begin(GL_QUAD_STRIP);            /* the quadrilateral 0 1 3 4 */
    cv(e, xy[0][0], xy[0][1], 0.25, 0);
    cv(e, xy[1][0], xy[1][1], 0.25, 1);
    cv(e, xy[4][0], xy[4][1], 0.25, 4);
    cv(e, xy[3][0], xy[3][1], 0.25, 3);
    g->End();
    white(e);
    fb_end(&k);
    want_polygon(&k, v, 3);
    want_value(&k, GL_PASS_THROUGH_TOKEN);
    want_value(&k, 1.0);
    want_polygon(&k, v, 4);
    want_value(&k, GL_PASS_THROUGH_TOKEN);
    want_value(&k, 2.0);
    want_polygon(&k, v, 5);
    want_value(&k, GL_PASS_THROUGH_TOKEN);
    want_value(&k, 3.0);
    want_polygon(&k, v, 5);             /* the fan covers the same polygon */
    want_value(&k, GL_PASS_THROUGH_TOKEN);
    want_value(&k, 4.0);
    s[0] = v[0];
    s[1] = v[1];
    s[2] = v[3];
    s[3] = v[4];
    want_polygon(&k, s, 4);
    want_value(&k, GL_PASS_THROUGH_TOKEN);
    want_value(&k, 5.0);
    want_polygon(&k, s, 4);
    fb_done(&k, "a triangle, a quadrilateral, a polygon, a fan and the strips");
    gls_expect_error(e, GL_NO_ERROR, "no error");
}

/* clipping (2.11, 2.13.8): the vertices on the volume's side, their colours interpolated */
static void f_clip(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    struct fbk k;
    struct fv a, b, c, v[4];
    double w = e->w;
    fb_begin(e, &k, 256, GL_3D_COLOR);
    g->Begin(GL_LINES);                 /* half of it inside */
    cv(e, -w / 2, 8, 0.75, 0);
    cv(e, w / 2, 8, -0.25, 1);
    g->End();
    g->PassThrough(1.0f);
    /* A (-48, 16), B (16, 8), C (16, 24): cut at x = 0, three quarters of the way from A */
    g->Begin(GL_TRIANGLES);
    cv(e, -48, 16, 0.5, 0);
    cv(e, 16, 8, -0.5, 1);
    cv(e, 16, 24, -0.5, 2);
    g->End();
    g->PassThrough(2.0f);
    tri(e, -30, 8, -10, 8, -20, 24, 0.0);       /* outside: nothing */
    g->Begin(GL_LINES);
    g->Vertex2f(-30.0f, 8.0f);
    g->Vertex2f(-10.0f, 24.0f);
    g->End();
    white(e);
    fb_end(&k);
    a = fvx(-w / 2, 8, 0.75, 0);
    b = fvx(w / 2, 8, -0.25, 1);
    c = fmix(&a, &b, 0.5);
    want_line(&k, 0, &c, &b);
    want_value(&k, GL_PASS_THROUGH_TOKEN);
    want_value(&k, 1.0);
    a = fvx(-48, 16, 0.5, 0);
    b = fvx(16, 8, -0.5, 1);
    c = fvx(16, 24, -0.5, 2);
    v[0] = fmix(&a, &b, 0.75);
    v[1] = b;
    v[2] = c;
    v[3] = fmix(&a, &c, 0.75);
    want_polygon(&k, v, 4);
    want_value(&k, GL_PASS_THROUGH_TOKEN);
    want_value(&k, 2.0);
    fb_done(&k, "a line and a triangle cut by the volume's side, nothing of those outside");
    gls_expect_error(e, GL_NO_ERROR, "no error");
}

/* culling (3.5.1): a culled polygon writes nothing */
static void f_cull(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    struct fbk k;
    struct fv v[3], r[3], p;
    v[0] = fvx(8, 8, 0, -1);
    v[1] = fvx(24, 8, 0, -1);
    v[2] = fvx(16, 24, 0, -1);
    r[0] = v[0];
    r[1] = v[2];
    r[2] = v[1];
    p = fvx(8, 8, 0, -1);
    g->Enable(GL_CULL_FACE);
    fb_begin(e, &k, 256, GL_2D);
    cw(e, 0.0);
    g->PassThrough(1.0f);
    ccw(e, 0.0);
    g->CullFace(GL_FRONT);
    g->PassThrough(2.0f);
    ccw(e, 0.0);
    g->PassThrough(3.0f);
    cw(e, 0.0);
    g->CullFace(GL_FRONT_AND_BACK);
    g->PassThrough(4.0f);
    cw(e, 0.0);
    ccw(e, 0.0);
    g->Begin(GL_POINTS);
    g->Vertex2f(8.0f, 8.0f);
    g->End();
    g->CullFace(GL_BACK);
    g->Disable(GL_CULL_FACE);
    fb_end(&k);
    want_value(&k, GL_PASS_THROUGH_TOKEN);
    want_value(&k, 1.0);
    want_polygon(&k, v, 3);
    want_value(&k, GL_PASS_THROUGH_TOKEN);
    want_value(&k, 2.0);
    want_value(&k, GL_PASS_THROUGH_TOKEN);
    want_value(&k, 3.0);
    want_polygon(&k, r, 3);
    want_value(&k, GL_PASS_THROUGH_TOKEN);
    want_value(&k, 4.0);
    want_point(&k, &p);
    fb_done(&k, "GL_BACK, GL_FRONT and GL_FRONT_AND_BACK");
    gls_expect_error(e, GL_NO_ERROR, "no error");
}

/* GL_FLAT (2.13.7): a polygon's vertices have its provoking vertex's colour (table 2.9) */
static void f_flat(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const double xy[5][2] = { { 8, 8 }, { 24, 8 }, { 28, 16 }, { 16, 24 }, { 4, 16 } };
    struct fbk k;
    struct fv v[5], a, b, c;
    int i;
    g->ShadeModel(GL_FLAT);
    fb_begin(e, &k, FB_MAX, GL_3D_COLOR);
    g->Begin(GL_TRIANGLES);
    for (i = 0; i < 3; i++) cv(e, xy[i][0], xy[i][1], 0.0, i);
    g->End();
    g->PassThrough(1.0f);
    g->Begin(GL_QUADS);
    for (i = 0; i < 4; i++) cv(e, xy[i][0], xy[i][1], 0.0, i);
    g->End();
    g->PassThrough(2.0f);
    g->Begin(GL_POLYGON);
    for (i = 0; i < 5; i++) cv(e, xy[i][0], xy[i][1], 0.0, i);
    g->End();
    g->PassThrough(3.0f);
    /* a triangle cut by the volume's side: the new vertices too */
    g->Begin(GL_TRIANGLES);
    cv(e, -48, 16, 0.5, 0);
    cv(e, 16, 8, -0.5, 1);
    cv(e, 16, 24, -0.5, 2);
    g->End();
    white(e);
    fb_end(&k);
    for (i = 0; i < 3; i++) v[i] = fvx(xy[i][0], xy[i][1], 0.0, 2);
    want_polygon(&k, v, 3);
    want_value(&k, GL_PASS_THROUGH_TOKEN);
    want_value(&k, 1.0);
    for (i = 0; i < 4; i++) v[i] = fvx(xy[i][0], xy[i][1], 0.0, 3);
    want_polygon(&k, v, 4);
    want_value(&k, GL_PASS_THROUGH_TOKEN);
    want_value(&k, 2.0);
    for (i = 0; i < 5; i++) v[i] = fvx(xy[i][0], xy[i][1], 0.0, 0);
    want_polygon(&k, v, 5);
    want_value(&k, GL_PASS_THROUGH_TOKEN);
    want_value(&k, 3.0);
    a = fvx(-48, 16, 0.5, 2);
    b = fvx(16, 8, -0.5, 2);
    c = fvx(16, 24, -0.5, 2);
    v[0] = fmix(&a, &b, 0.75);
    v[1] = b;
    v[2] = c;
    v[3] = fmix(&a, &c, 0.75);
    want_polygon(&k, v, 4);
    fb_done(&k, "a triangle and a quadrilateral (the last vertex), a polygon (the first), a cut triangle");
    g->ShadeModel(GL_SMOOTH);
    gls_expect_error(e, GL_NO_ERROR, "no error");
}

/* GL_FLAT for lines: both ends have the second vertex's colour, also the end the clipping makes */
static void f_flat_lines(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    struct fbk k;
    struct fv a, b, c;
    double w = e->w;
    g->ShadeModel(GL_FLAT);
    fb_begin(e, &k, 256, GL_3D_COLOR);
    g->Begin(GL_LINE_STRIP);
    cv(e, 8, 8, 0, 0);
    cv(e, 24, 8, 0, 1);
    cv(e, 24, 24, 0, 2);
    g->End();
    g->Begin(GL_LINES);
    cv(e, -w / 2, 16, 0.75, 3);
    cv(e, w / 2, 16, -0.25, 4);
    g->End();
    white(e);
    fb_end(&k);
    a = fvx(8, 8, 0, 1);
    b = fvx(24, 8, 0, 1);
    want_line(&k, GL_LINE_RESET_TOKEN, &a, &b);
    b = fvx(24, 8, 0, 2);
    c = fvx(24, 24, 0, 2);
    want_line(&k, GL_LINE_TOKEN, &b, &c);
    a = fvx(0, 16, 0.25, 4);
    b = fvx(w / 2, 16, -0.25, 4);
    want_line(&k, GL_LINE_RESET_TOKEN, &a, &b);
    fb_done(&k, "a strip's segments and a cut line");
    g->ShadeModel(GL_SMOOTH);
    gls_expect_error(e, GL_NO_ERROR, "no error");
}

/* two-sided lighting (2.13.1): a back-facing polygon has the back colour;
 * the colours are the materials' emission (no light, no ambient) */
static void f_twoside(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLfloat zero[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    static const GLfloat front[4] = { 1.0f, 0.25f, 0.0f, 1.0f }, back[4] = { 0.0f, 0.5f, 1.0f, 1.0f };
    struct fbk k;
    struct fv v[3], r[3], a, b;
    int i, j;
    v[0] = fvx(8, 8, 0, -1);
    v[1] = fvx(24, 8, 0, -1);
    v[2] = fvx(16, 24, 0, -1);
    g->LightModelfv(GL_LIGHT_MODEL_AMBIENT, zero);
    g->LightModeli(GL_LIGHT_MODEL_TWO_SIDE, 1);
    g->Materialfv(GL_FRONT, GL_EMISSION, front);
    g->Materialfv(GL_BACK, GL_EMISSION, back);
    g->Enable(GL_LIGHTING);
    fb_begin(e, &k, 256, GL_3D_COLOR);
    ccw(e, 0.0);
    g->PassThrough(1.0f);
    cw(e, 0.0);
    g->PassThrough(2.0f);
    g->Begin(GL_LINES);                 /* a line has the front colour */
    g->Vertex2f(8.0f, 8.0f);
    g->Vertex2f(24.0f, 8.0f);
    g->End();
    g->PassThrough(3.0f);
    g->LightModeli(GL_LIGHT_MODEL_TWO_SIDE, 0);
    cw(e, 0.0);                         /* one-sided: the front colour for both faces */
    fb_end(&k);
    g->Disable(GL_LIGHTING);
    g->Materialfv(GL_FRONT_AND_BACK, GL_EMISSION, zero);
    {
        static const GLfloat amb[4] = { 0.2f, 0.2f, 0.2f, 1.0f };
        g->LightModelfv(GL_LIGHT_MODEL_AMBIENT, amb);
    }
    for (i = 0; i < 3; i++)
        for (j = 0; j < 4; j++) v[i].c[j] = front[j];
    r[0] = v[0];
    r[1] = v[2];
    r[2] = v[1];
    want_polygon(&k, v, 3);
    want_value(&k, GL_PASS_THROUGH_TOKEN);
    want_value(&k, 1.0);
    a = v[0];
    b = v[1];
    for (i = 0; i < 3; i++)
        for (j = 0; j < 4; j++) v[i].c[j] = back[j];
    {
        struct fv t = v[1];
        v[1] = v[2];
        v[2] = t;
    }
    want_polygon(&k, v, 3);
    want_value(&k, GL_PASS_THROUGH_TOKEN);
    want_value(&k, 2.0);
    want_line(&k, 0, &a, &b);
    want_value(&k, GL_PASS_THROUGH_TOKEN);
    want_value(&k, 3.0);
    want_polygon(&k, r, 3);
    fb_done(&k, "the front face, the back face, a line, the back face one-sided");
    gls_expect_error(e, GL_NO_ERROR, "no error");
}

/* the polygon mode (3.5.4): GL_LINE gives the polygon's edges, GL_POINT its vertices, each face its own mode */
static void f_polymode(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    struct fbk k;
    struct fv v[4], s[4][2], p[4];
    int i;
    v[0] = fvx(8, 8, 0, -1);
    v[1] = fvx(24, 8, 0, -1);
    v[2] = fvx(16, 24, 0, -1);
    g->PolygonMode(GL_FRONT_AND_BACK, GL_LINE);
    fb_begin(e, &k, FB_MAX, GL_2D);
    ccw(e, 0.0);
    g->PassThrough(1.0f);
    g->Begin(GL_QUADS);                 /* no inner edge appears */
    g->Vertex2f(8.0f, 8.0f);
    g->Vertex2f(24.0f, 8.0f);
    g->Vertex2f(24.0f, 24.0f);
    g->Vertex2f(8.0f, 24.0f);
    g->End();
    g->PassThrough(3.0f);
    g->PolygonMode(GL_FRONT, GL_FILL);
    g->PolygonMode(GL_BACK, GL_POINT);
    ccw(e, 0.0);                        /* the front face: filled */
    g->PassThrough(4.0f);
    cw(e, 0.0);                         /* the back face: its vertices */
    g->PolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    fb_end(&k);
    for (i = 0; i < 3; i++) {
        s[i][0] = v[i];
        s[i][1] = v[(i + 1) % 3];
    }
    want_edges(&k, s, 3);
    want_value(&k, GL_PASS_THROUGH_TOKEN);
    want_value(&k, 1.0);
    p[0] = fvx(8, 8, 0, -1);
    p[1] = fvx(24, 8, 0, -1);
    p[2] = fvx(24, 24, 0, -1);
    p[3] = fvx(8, 24, 0, -1);
    for (i = 0; i < 4; i++) {
        s[i][0] = p[i];
        s[i][1] = p[(i + 1) % 4];
    }
    want_edges(&k, s, 4);
    want_value(&k, GL_PASS_THROUGH_TOKEN);
    want_value(&k, 3.0);
    want_polygon(&k, v, 3);
    want_value(&k, GL_PASS_THROUGH_TOKEN);
    want_value(&k, 4.0);
    want_points(&k, v, 3);
    fb_done(&k, "GL_LINE: a triangle, a quadrilateral; GL_POINT for the back face only");
    gls_expect_error(e, GL_NO_ERROR, "no error");
}

/* edge flags (2.6.2) under GL_LINE and GL_POINT: only boundary edges and
 * their first vertices are written; a cut edge keeps its flag, the edge
 * along the volume's side is a boundary edge (2.13.8); the arrays' flags */
static void f_edgeflag(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLfloat xy[4][2] = { { 8, 8 }, { 24, 8 }, { 24, 24 }, { 8, 24 } };
    static const GLboolean ef[4] = { GL_TRUE, GL_FALSE, GL_TRUE, GL_FALSE };
    struct fbk k;
    struct fv v[3], s[4][2], p[4];
    int i;
    v[0] = fvx(8, 8, 0, -1);
    v[1] = fvx(24, 8, 0, -1);
    v[2] = fvx(16, 24, 0, -1);
    g->PolygonMode(GL_FRONT_AND_BACK, GL_LINE);
    fb_begin(e, &k, FB_MAX, GL_2D);
    tri(e, -48, 16, 16, 8, 16, 24, 0.0);        /* cut by the volume's side: the edge along it too */
    g->PassThrough(0.5f);
    g->Begin(GL_TRIANGLES);             /* the edge from the second vertex is no boundary */
    g->Vertex2f(8.0f, 8.0f);
    g->EdgeFlag(GL_FALSE);
    g->Vertex2f(24.0f, 8.0f);
    g->EdgeFlag(GL_TRUE);
    g->Vertex2f(16.0f, 24.0f);
    g->End();
    g->PassThrough(1.0f);
    g->Begin(GL_TRIANGLES);             /* A-B is no boundary: its part inside neither */
    g->EdgeFlag(GL_FALSE);
    g->Vertex2f(-48.0f, 16.0f);
    g->EdgeFlag(GL_TRUE);
    g->Vertex2f(16.0f, 8.0f);
    g->Vertex2f(16.0f, 24.0f);
    g->End();
    g->PassThrough(2.0f);
    g->EnableClientState(GL_VERTEX_ARRAY);
    g->EnableClientState(GL_EDGE_FLAG_ARRAY);
    g->VertexPointer(2, GL_FLOAT, 0, xy);
    g->EdgeFlagPointer(0, ef);
    g->DrawArrays(GL_QUADS, 0, 4);
    g->DisableClientState(GL_EDGE_FLAG_ARRAY);
    g->DisableClientState(GL_VERTEX_ARRAY);
    g->PassThrough(3.0f);
    g->PolygonMode(GL_FRONT_AND_BACK, GL_POINT);
    g->Begin(GL_TRIANGLES);
    g->Vertex2f(8.0f, 8.0f);
    g->EdgeFlag(GL_FALSE);
    g->Vertex2f(24.0f, 8.0f);
    g->EdgeFlag(GL_TRUE);
    g->Vertex2f(16.0f, 24.0f);
    g->End();
    g->PolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    fb_end(&k);
    p[0] = fvx(0, 10, 0, -1);           /* A-B at x = 0 */
    p[1] = fvx(16, 8, 0, -1);
    p[2] = fvx(16, 24, 0, -1);
    p[3] = fvx(0, 22, 0, -1);           /* C-A at x = 0 */
    for (i = 0; i < 4; i++) {
        s[i][0] = p[i];
        s[i][1] = p[(i + 1) % 4];
    }
    want_edges(&k, s, 4);
    want_value(&k, GL_PASS_THROUGH_TOKEN);
    want_value(&k, 0.5);
    s[0][0] = v[0];
    s[0][1] = v[1];
    s[1][0] = v[2];
    s[1][1] = v[0];
    want_edges(&k, s, 2);
    want_value(&k, GL_PASS_THROUGH_TOKEN);
    want_value(&k, 1.0);
    s[0][0] = p[1];
    s[0][1] = p[2];
    s[1][0] = p[2];
    s[1][1] = p[3];
    s[2][0] = p[3];
    s[2][1] = p[0];
    want_edges(&k, s, 3);
    want_value(&k, GL_PASS_THROUGH_TOKEN);
    want_value(&k, 2.0);
    s[0][0] = fvx(8, 8, 0, -1);
    s[0][1] = fvx(24, 8, 0, -1);
    s[1][0] = fvx(24, 24, 0, -1);
    s[1][1] = fvx(8, 24, 0, -1);
    want_edges(&k, s, 2);
    want_value(&k, GL_PASS_THROUGH_TOKEN);
    want_value(&k, 3.0);
    p[0] = v[0];
    p[1] = v[2];
    want_points(&k, p, 2);
    fb_done(&k, "a cut triangle, a flagged one, a flagged cut one, the edge flag array; GL_POINT");
    gls_expect_error(e, GL_NO_ERROR, "no error");
}

/* glBitmap, glDrawPixels and glCopyPixels: their token and the raster position (5.3) */
static void f_pixels(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLubyte bits[4] = { 0xff, 0xff, 0xff, 0xff };
    static const GLenum tok[3] = { GL_BITMAP_TOKEN, GL_DRAW_PIXEL_TOKEN, GL_COPY_PIXEL_TOKEN };
    struct fbk k;
    struct fv v;
    int i;
    fb_begin(e, &k, 256, GL_4D_COLOR_TEXTURE);
    pcol(e, 2);
    g->TexCoord2f(0.25f, 0.5f);
    g->RasterPos4f(24.0f, 16.0f, 1.0f, 2.0f);   /* window (12, 8), object z 0.5, w 2; itself no token */
    white(e);
    g->TexCoord2f(0.0f, 0.0f);
    g->Bitmap(8, 4, 0.0f, 0.0f, 0.0f, 0.0f, bits);
    g->DrawPixels(1, 1, GL_RGBA, GL_UNSIGNED_BYTE, bits);
    g->CopyPixels(0, 0, 1, 1, GL_COLOR);
    g->RasterPos2f(-20.0f, 8.0f);       /* invalid: the commands are ignored */
    g->Bitmap(8, 4, 0.0f, 0.0f, 0.0f, 0.0f, bits);
    g->DrawPixels(1, 1, GL_RGBA, GL_UNSIGNED_BYTE, bits);
    g->CopyPixels(0, 0, 1, 1, GL_COLOR);
    g->RasterPos2f(0.0f, 0.0f);
    fb_end(&k);
    v = fvx(12.0, 8.0, 0.5, 2);
    v.p[3] = 2.0;
    v.t[0] = 0.25;
    v.t[1] = 0.5;
    for (i = 0; i < 3; i++) {
        want_value(&k, tok[i]);
        want_vertex(&k, &v);
    }
    fb_done(&k, "three tokens with the raster position, its colour and coordinates");
    gls_expect_error(e, GL_NO_ERROR, "no error");
}

/* vertex arrays: positions and float colours, by glDrawArrays and glDrawElements */
static void f_arrays(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLfloat xy[4][2] = { { 8, 8 }, { 24, 8 }, { 24, 24 }, { 8, 24 } };
    static const GLfloat col[4][3] = { { 0.125f, 0.25f, 0.5f }, { 0.25f, 0.5f, 0.125f }, { 0.5f, 0.125f, 0.25f },
                                       { 0.75f, 0.75f, 0.75f } };
    static const GLubyte ix[3] = { 3, 1, 0 };
    struct fbk k;
    struct fv v[4];
    int i, j;
    for (i = 0; i < 4; i++) {
        v[i] = fvx(xy[i][0], xy[i][1], 0.0, -1);
        for (j = 0; j < 3; j++) v[i].c[j] = col[i][j];
    }
    g->EnableClientState(GL_VERTEX_ARRAY);
    g->EnableClientState(GL_COLOR_ARRAY);
    g->VertexPointer(2, GL_FLOAT, 0, xy);
    g->ColorPointer(3, GL_FLOAT, 0, col);
    fb_begin(e, &k, 256, GL_3D_COLOR);
    g->DrawArrays(GL_QUADS, 0, 4);
    g->PassThrough(1.0f);
    g->DrawElements(GL_POINTS, 3, GL_UNSIGNED_BYTE, ix);
    g->DisableClientState(GL_VERTEX_ARRAY);
    g->DisableClientState(GL_COLOR_ARRAY);
    white(e);
    fb_end(&k);
    want_polygon(&k, v, 4);
    want_value(&k, GL_PASS_THROUGH_TOKEN);
    want_value(&k, 1.0);
    want_point(&k, &v[3]);
    want_point(&k, &v[1]);
    want_point(&k, &v[0]);
    fb_done(&k, "glDrawArrays and glDrawElements");
    gls_expect_error(e, GL_NO_ERROR, "no error");
}

static void f_errors(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    struct fbk k;
    GLint v = -1, r;
    g->FeedbackBuffer(-1, GL_2D, fbuf);
    gls_expect_error(e, GL_INVALID_VALUE, "glFeedbackBuffer of a negative size");
    g->FeedbackBuffer(8, GL_POINT_TOKEN, fbuf);
    gls_expect_error(e, GL_INVALID_ENUM, "glFeedbackBuffer of no type");
    g->FeedbackBuffer(0, GL_2D, fbuf);
    g->RenderMode(GL_FEEDBACK);
    gls_expect_error(e, GL_INVALID_OPERATION, "glRenderMode(GL_FEEDBACK) without a buffer");
    g->RenderMode(GL_RENDER);
    g->GetError();
    fb_begin(e, &k, 16, GL_2D);
    g->GetIntegerv(GL_RENDER_MODE, &v);
    gls_say(e, v == GL_FEEDBACK, "GL_RENDER_MODE in feedback", "%x", (unsigned)v);
    g->FeedbackBuffer(8, GL_3D, fbuf);
    gls_expect_error(e, GL_INVALID_OPERATION, "glFeedbackBuffer in feedback");
    g->GetIntegerv(GL_FEEDBACK_BUFFER_SIZE, &v);
    gls_say(e, v == 16, "the buffer is kept", "%d", v);
    /* from feedback straight into selection and back */
    g->SelectBuffer(16, sbuf);
    r = g->RenderMode(GL_SELECT);
    gls_say(e, r == 0, "feedback left with nothing written", "%d", r);
    g->PushName(3);
    ccw(e, 0.0);
    r = g->RenderMode(GL_FEEDBACK);
    gls_say(e, r == 1 && sbuf[0] == 1 && sbuf[3] == 3, "selection left for feedback: its record", "%d hits, name %u", r,
            sbuf[3]);
    g->Begin(GL_POINTS);
    g->Vertex2f(8.0f, 8.0f);
    g->End();
    r = g->RenderMode(GL_RENDER);
    gls_say(e, r == 3, "feedback left: a point", "%d values", r);
    gls_expect_error(e, GL_NO_ERROR, "no error");
}

/* after the modes a draw reaches the framebuffer again, and nothing did in them */
static void f_render(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const double red[4] = { 1.0, 0.0, 0.0, 1.0 };
    struct fbk k;
    gls_clear_to(e, 0, 0, 0, 255);
    sel_begin(e, 64);
    g->Color4ub(0, 255, 0, 255);
    g->Rectf(0.0f, 0.0f, (GLfloat)e->w, (GLfloat)e->h);
    g->RenderMode(GL_RENDER);
    fb_begin(e, &k, 64, GL_2D);
    g->Rectf(0.0f, 0.0f, (GLfloat)e->w, (GLfloat)e->h);
    g->RenderMode(GL_RENDER);
    gls_check(e, "nothing is drawn in selection and feedback");
    g->Color4ub(255, 0, 0, 255);
    g->Rectf(0.0f, 0.0f, (GLfloat)e->w, (GLfloat)e->h);
    gls_m_fill(e, red);
    gls_check(e, "a draw after them");
    white(e);
}

/* glClear in selection or feedback changes no buffer (5.2, 5.3: no
 * fragments are rendered; Mesa clears only in GL_RENDER) and writes no
 * record: the colour, depth and stencil read back as cleared before */
static void clear_in_mode(struct gls *e, int feedback)
{
    const struct gls_gl *g = &e->gl;
    const char *what = feedback ? "glClear in feedback" : "glClear in selection";
    GLint sbits = 0;
    GLfloat z = -1.0f;
    GLubyte st = 0;
    struct fbk k;
    g->GetIntegerv(GL_STENCIL_BITS, &sbits);
    g->ClearDepth(0.25);
    g->ClearStencil(0x5a);
    g->Clear(GL_DEPTH_BUFFER_BIT | (sbits ? GL_STENCIL_BUFFER_BIT : 0));
    gls_clear_to(e, 0, 0, 255, 255);
    g->ClearColor(0.0f, 1.0f, 0.0f, 1.0f);
    g->ClearDepth(1.0);
    g->ClearStencil(0xa5);
    if (feedback) fb_begin(e, &k, 64, GL_3D);
    else sel_begin(e, 64);
    g->Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | (sbits ? GL_STENCIL_BUFFER_BIT : 0));
    if (sbits) {                        /* the masked stencil clear, a quad in GL_RENDER */
        g->StencilMask(0x0f);
        g->Clear(GL_STENCIL_BUFFER_BIT);
        g->StencilMask(0xff);
    }
    if (feedback) {
        fb_end(&k);
        fb_done(&k, "no value");
    } else {
        sel_end(e, 0, 0, "no record");
    }
    gls_check(e, what);
    g->ReadPixels(e->w / 2, e->h / 2, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &z);
    gls_say(e, dabs(z - 0.25) <= 1e-3, what, "the depth stays 0.25: %d/1000", (int)(z * 1000.0f));
    if (sbits) {
        g->ReadPixels(e->w / 2, e->h / 2, 1, 1, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, &st);
        gls_say(e, st == 0x5a, what, "the stencil stays 5a: %x", st);
    }
    g->ClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    g->ClearStencil(0);
    g->Clear(GL_DEPTH_BUFFER_BIT | (sbits ? GL_STENCIL_BUFFER_BIT : 0));
    gls_expect_error(e, GL_NO_ERROR, "no error");
}

static void s_clear(struct gls *e) { clear_in_mode(e, 0); }
static void f_clear(struct gls *e) { clear_in_mode(e, 1); }

const struct gls_scene gls_scenes_select[] = {
    { "select", "hits", s_hits },
    { "select", "names", s_names },
    { "select", "depth", s_depth },
    { "select", "clip", s_clip },
    { "select", "cull", s_cull },
    { "select", "polymode", s_polymode },
    { "select", "overflow", s_overflow },
    { "select", "rpos", s_rpos },
    { "select", "prims", s_prims },
    { "select", "arrays", s_arrays },
    { "select", "pick", s_pick },
    { "select", "errors", s_select_errors },
    { "select", "clear", s_clear },
    { "feedback", "formats", f_formats },
    { "feedback", "tokens", f_tokens },
    { "feedback", "reset", f_reset },
    { "feedback", "passthrough", f_passthrough },
    { "feedback", "overflow", f_overflow },
    { "feedback", "polygons", f_polygons },
    { "feedback", "clip", f_clip },
    { "feedback", "cull", f_cull },
    { "feedback", "flat", f_flat },
    { "feedback", "flat-lines", f_flat_lines },
    { "feedback", "twoside", f_twoside },
    { "feedback", "polymode", f_polymode },
    { "feedback", "edgeflag", f_edgeflag },
    { "feedback", "pixels", f_pixels },
    { "feedback", "arrays", f_arrays },
    { "feedback", "errors", f_errors },
    { "feedback", "render", f_render },
    { "feedback", "clear", f_clear },
    { NULL, NULL, NULL },
};

/* before every scene: the render mode back to GL_RENDER (the buffers stay: GL has no way to take them back) */
void gls_reset_select(struct gls *e)
{
    e->gl.RenderMode(GL_RENDER);
    e->gl.EdgeFlag(GL_TRUE);
}
