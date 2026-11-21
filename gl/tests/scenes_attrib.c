/* SPDX-License-Identifier: MIT */
/*
 * scenes_attrib.c - the scenes of the attribute stacks
 * (docs/history/plans/gl11-plan.md 5, WP2): group `attrib`, a scene for each of
 * glPushAttrib's twenty groups, `all`, `depth` (GL_MAX_ATTRIB_STACK_DEPTH,
 * overflow, underflow) and `client` (glPushClientAttrib, its depth).
 * Written against the GL API and judged against scenes.c's model
 * (scenes_int.h).
 *
 * Each group's scene sets a state A, pushes the group, sets a state B and
 * draws under it (so the hardware holds B; that picture is cleared, not
 * judged), pops, and then judges glGet against A and a picture drawn under
 * A: a group that comes back but is not sent to the hardware again shows
 * in the picture. Most scenes also pop the other groups over a change of
 * their own state, which must stay. State that belongs to an entry another
 * package of the GL 1.1 completion builds (glLineStipple, glPolygonStipple,
 * glLogicOp, glEdgeFlag, glRasterPos, glIndex, glPixelTransfer,
 * glPixelZoom, glMapGrid, glListBase, glClearAccum) is probed first: while
 * the entry answers GL_INVALID_OPERATION its part is skipped with an
 * "info" line, so the scenes run on every build of the branch.
 */
#include "scenes_int.h"

/* ------------------------------------------------------------ helpers */

/* the error since the last look (all of them cleared) */
static GLenum err(struct gls *e)
{
    GLenum r = e->gl.GetError();
    while (e->gl.GetError() != GL_NO_ERROR) { }
    return r;
}

/* the calls since the last look raised no error: the entry exists on this
 * build; otherwise its part is skipped */
static int works(struct gls *e, const char *what)
{
    GLenum r = err(e);
    if (r == GL_NO_ERROR) return 1;
    gls_note(e, "%s answers %x: its part is skipped", what, r);
    return 0;
}

static void geti(struct gls *e, GLenum pname, GLint want, const char *what)
{
    GLint v[4] = { -12345, -12345, -12345, -12345 };
    e->gl.GetIntegerv(pname, v);
    gls_say(e, v[0] == want, what, "%d (want %d)", v[0], want);
}

static void geti2(struct gls *e, GLenum pname, GLint a, GLint b, const char *what)
{
    GLint v[4] = { -12345, -12345, -12345, -12345 };
    e->gl.GetIntegerv(pname, v);
    gls_say(e, v[0] == a && v[1] == b, what, "%d %d (want %d %d)", v[0], v[1], a, b);
}

static int near(GLfloat a, double b)
{
    double d = a - b;
    return d < 1e-5 && d > -1e-5;
}

/* n floats of pname against want (printed in thousandths: the format has no %f) */
static void getf(struct gls *e, GLenum pname, int n, const double *want, const char *what)
{
    GLfloat v[16];
    int k, ok = 1;
    for (k = 0; k < 16; k++) v[k] = -12345.0f;
    e->gl.GetFloatv(pname, v);
    for (k = 0; k < n; k++) ok &= near(v[k], want[k]);
    gls_say(e, ok, what, "%d %d %d %d (thousandths; want %d %d %d %d)", (int)(v[0] * 1000), (int)(v[1] * 1000),
            n > 2 ? (int)(v[2] * 1000) : 0, n > 3 ? (int)(v[3] * 1000) : 0, (int)(want[0] * 1000),
            n > 1 ? (int)(want[1] * 1000) : 0, n > 2 ? (int)(want[2] * 1000) : 0, n > 3 ? (int)(want[3] * 1000) : 0);
}

static void getf1(struct gls *e, GLenum pname, double want, const char *what)
{
    getf(e, pname, 1, &want, what);
}

static void isen(struct gls *e, GLenum cap, int want, const char *what)
{
    GLboolean v = e->gl.IsEnabled(cap);
    gls_say(e, (v != GL_FALSE) == (want != 0), what, "%d (want %d)", v != GL_FALSE, want != 0);
}

/* the model: [x0, x1) x [y0, y1) in colour b (integer edges: whole pixels,
 * every sample of them under forced FSAA) */
static void mrect(struct gls *e, int x0, int y0, int x1, int y1, const GLubyte b[4], int how)
{
    double c[4];
    int x, y, k;
    for (k = 0; k < 4; k++) c[k] = b[k] / 255.0;
    for (y = y0; y < y1; y++)
        for (x = x0; x < x1; x++) gls_m_set(e, x, y, c, how);
}

static void ub4(GLubyte *b, int r, int g, int bl, int a)
{
    b[0] = (GLubyte)r;
    b[1] = (GLubyte)g;
    b[2] = (GLubyte)bl;
    b[3] = (GLubyte)a;
}

/* glRectf in colour b */
static void rect(struct gls *e, int x0, int y0, int x1, int y1, const GLubyte b[4])
{
    e->gl.Color4ub(b[0], b[1], b[2], b[3]);
    e->gl.Rectf((GLfloat)x0, (GLfloat)y0, (GLfloat)x1, (GLfloat)y1);
}

/* the stack is empty again (every scene pops what it pushed) */
static void balanced(struct gls *e)
{
    geti(e, GL_ATTRIB_STACK_DEPTH, 0, "GL_ATTRIB_STACK_DEPTH at the end");
}

/* ------------------------------------------------------------ the groups */

/* GL_CURRENT_BIT (table 6.5): colour, texture coordinates, normal, edge
 * flag, index, raster position; a rectangle in the current colour before
 * and after the pop */
static void s_current(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const double red[4] = { 1, 0, 0, 1 }, tc[4] = { 0.25, 0.5, 0, 1 }, up[3] = { 0, 1, 0 };
    static const double blue[4] = { 0, 0, 1, 1 };
    GLubyte b[4];
    int w2 = e->w / 2, h2 = e->h / 2, have_edge, have_index, have_rpos;
    GLboolean flag = GL_TRUE;
    GLfloat rp[4];
    g->PushAttrib(GL_CURRENT_BIT);      /* the whole scene: what it leaves goes (the raster position) */
    gls_clear_to(e, 0, 0, 0, 255);
    g->Color4ub(255, 0, 0, 255);
    g->TexCoord4f(0.25f, 0.5f, 0.0f, 1.0f);
    g->Normal3f(0.0f, 1.0f, 0.0f);
    err(e);
    g->EdgeFlag(GL_FALSE);
    have_edge = works(e, "glEdgeFlag");
    g->Indexf(3.0f);
    have_index = works(e, "glIndexf");
    g->RasterPos2f(10.0f, 20.0f);
    have_rpos = works(e, "glRasterPos2f");
    g->PushAttrib(GL_CURRENT_BIT);
    g->Color4ub(0, 255, 0, 255);
    g->TexCoord4f(1.0f, 1.0f, 1.0f, 2.0f);
    g->Normal3f(1.0f, 0.0f, 0.0f);
    if (have_edge) g->EdgeFlag(GL_TRUE);
    if (have_index) g->Indexf(5.0f);
    if (have_rpos) g->RasterPos2f(-1000.0f, 5.0f);  /* outside the view volume: invalid */
    g->Rectf(2.0f, 2.0f, (GLfloat)(w2 - 2), (GLfloat)h2);
    ub4(b, 0, 255, 0, 255);
    mrect(e, 2, 2, w2 - 2, h2, b, 1);
    g->PopAttrib();
    g->Rectf((GLfloat)(w2 + 2), 2.0f, (GLfloat)(e->w - 2), (GLfloat)h2);
    ub4(b, 255, 0, 0, 255);
    mrect(e, w2 + 2, 2, e->w - 2, h2, b, 1);
    getf(e, GL_CURRENT_COLOR, 4, red, "GL_CURRENT_COLOR");
    getf(e, GL_CURRENT_TEXTURE_COORDS, 4, tc, "GL_CURRENT_TEXTURE_COORDS");
    getf(e, GL_CURRENT_NORMAL, 3, up, "GL_CURRENT_NORMAL");
    if (have_edge) {
        g->GetBooleanv(GL_EDGE_FLAG, &flag);
        gls_say(e, flag == GL_FALSE, "GL_EDGE_FLAG", "%d", flag);
    }
    if (have_index) getf1(e, GL_CURRENT_INDEX, 3.0, "GL_CURRENT_INDEX");
    if (have_rpos) {
        g->GetFloatv(GL_CURRENT_RASTER_POSITION, rp);
        gls_say(e, near(rp[0], 10.0) && near(rp[1], 20.0), "GL_CURRENT_RASTER_POSITION", "%d %d", (int)rp[0], (int)rp[1]);
        flag = GL_FALSE;
        g->GetBooleanv(GL_CURRENT_RASTER_POSITION_VALID, &flag);
        gls_say(e, flag == GL_TRUE, "GL_CURRENT_RASTER_POSITION_VALID", "%d", flag);
    }
    /* a pop of the other groups leaves the current values */
    g->PushAttrib(GL_ALL_ATTRIB_BITS & ~GL_CURRENT_BIT);
    g->Color4ub(0, 0, 255, 255);
    g->PopAttrib();
    getf(e, GL_CURRENT_COLOR, 4, blue, "GL_CURRENT_COLOR after a pop of the other groups");
    g->Rectf(2.0f, (GLfloat)(h2 + 2), (GLfloat)(e->w - 2), (GLfloat)(e->h - 2));
    ub4(b, 0, 0, 255, 255);
    mrect(e, 2, h2 + 2, e->w - 2, e->h - 2, b, 1);
    gls_check(e, "the current colour before and after the pop");
    g->PopAttrib();
    balanced(e);
}

/* GL_POINT_BIT: the size, GL_POINT_SMOOTH; points of one pixel after the pop */
static void s_point(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const int pts[5][2] = { { 3, 3 }, { 10, 7 }, { 20, 15 }, { 31, 2 }, { 5, 25 } };
    double c[4];
    GLubyte b[4];
    int i;
    g->PointSize(1.0f);
    g->Disable(GL_POINT_SMOOTH);
    g->PushAttrib(GL_POINT_BIT);
    g->PointSize(4.0f);
    g->Enable(GL_POINT_SMOOTH);
    g->Begin(GL_POINTS);
    g->Vertex2f(8.5f, 8.5f);
    g->End();
    g->PopAttrib();
    getf1(e, GL_POINT_SIZE, 1.0, "GL_POINT_SIZE");
    isen(e, GL_POINT_SMOOTH, 0, "GL_POINT_SMOOTH");
    gls_clear_to(e, 0, 0, 0, 255);
    g->Begin(GL_POINTS);
    for (i = 0; i < 5; i++) {
        if (pts[i][0] >= e->w || pts[i][1] >= e->h) continue;
        gls_colour_of(i + 1, c, b);
        gls_col(e, b);
        gls_vtx(e, pts[i][0] + 0.5, pts[i][1] + 0.5);
        gls_m_set(e, pts[i][0], pts[i][1], c, 1);
    }
    g->End();
    gls_check(e, "points of size 1 after the pop");
    g->PushAttrib(GL_ALL_ATTRIB_BITS & ~GL_POINT_BIT);
    g->PointSize(2.0f);
    g->PopAttrib();
    getf1(e, GL_POINT_SIZE, 2.0, "GL_POINT_SIZE after a pop of the other groups");
    g->PointSize(1.0f);
    balanced(e);
}

/* GL_LINE_BIT: the width, the stipple and its enable, GL_LINE_SMOOTH; a
 * plain line after the pop */
static void s_line(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    double c[4];
    GLubyte b[4];
    int have;
    g->LineWidth(1.0f);
    g->Disable(GL_LINE_SMOOTH);
    g->Disable(GL_LINE_STIPPLE);
    err(e);
    g->LineStipple(3, 0xaaaa);           /* kept, not on */
    have = works(e, "glLineStipple");
    g->PushAttrib(GL_LINE_BIT);
    g->LineWidth(3.0f);
    g->Enable(GL_LINE_SMOOTH);
    g->Enable(GL_LINE_STIPPLE);
    if (have) g->LineStipple(1, 0x0f0f);
    g->Begin(GL_LINES);
    g->Vertex2f(4.5f, 10.5f);
    g->Vertex2f(40.5f, 10.5f);
    g->End();
    g->PopAttrib();
    getf1(e, GL_LINE_WIDTH, 1.0, "GL_LINE_WIDTH");
    isen(e, GL_LINE_SMOOTH, 0, "GL_LINE_SMOOTH");
    isen(e, GL_LINE_STIPPLE, 0, "GL_LINE_STIPPLE");
    if (have) {
        geti(e, GL_LINE_STIPPLE_PATTERN, 0xaaaa, "GL_LINE_STIPPLE_PATTERN");
        geti(e, GL_LINE_STIPPLE_REPEAT, 3, "GL_LINE_STIPPLE_REPEAT");
    }
    gls_clear_to(e, 0, 0, 0, 255);
    gls_colour_of(2, c, b);
    gls_col(e, b);
    g->Begin(GL_LINES);
    gls_vtx(e, 4.5, 10.5);
    gls_vtx(e, 40.5, 10.5);
    gls_vtx(e, 30.5, 14.5);
    gls_vtx(e, 30.5, 40.5);
    g->End();
    gls_m_line(e, 4.5, 10.5, 40.5, 10.5, c);
    gls_m_line(e, 30.5, 14.5, 30.5, 40.5, c);   /* (every drawable is at least 64 x 48) */
    gls_check(e, "solid lines of width 1 after the pop");
    g->PushAttrib(GL_ALL_ATTRIB_BITS & ~GL_LINE_BIT);
    g->LineWidth(2.0f);
    g->PopAttrib();
    getf1(e, GL_LINE_WIDTH, 2.0, "GL_LINE_WIDTH after a pop of the other groups");
    g->LineWidth(1.0f);
    if (have) g->LineStipple(1, 0xffff);
    balanced(e);
}

/* GL_POLYGON_BIT: culling, the front face, polygon modes, the offset and
 * the polygon enables; a front and a back rectangle after the pop */
static void s_polygon(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLubyte a[4], bb[4];
    int w2 = e->w / 2;
    g->Enable(GL_CULL_FACE);
    g->CullFace(GL_BACK);
    g->FrontFace(GL_CCW);
    g->PolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    g->PolygonOffset(1.0f, 2.0f);
    g->Disable(GL_POLYGON_OFFSET_FILL);
    g->PushAttrib(GL_POLYGON_BIT);
    g->CullFace(GL_FRONT);
    g->FrontFace(GL_CW);
    g->PolygonMode(GL_FRONT, GL_LINE);
    g->PolygonMode(GL_BACK, GL_POINT);
    g->PolygonOffset(0.0f, 0.0f);
    g->Enable(GL_POLYGON_OFFSET_FILL);
    g->Enable(GL_POLYGON_OFFSET_LINE);
    g->Enable(GL_POLYGON_STIPPLE);
    g->Disable(GL_CULL_FACE);
    g->Rectf(2.0f, 2.0f, 20.0f, 20.0f);
    g->PopAttrib();
    {
        GLint m[2] = { 0, 0 };
        g->GetIntegerv(GL_POLYGON_MODE, m);
        gls_say(e, m[0] == GL_FILL && m[1] == GL_FILL, "GL_POLYGON_MODE", "%x %x", m[0], m[1]);
    }
    geti(e, GL_CULL_FACE_MODE, GL_BACK, "GL_CULL_FACE_MODE");
    geti(e, GL_FRONT_FACE, GL_CCW, "GL_FRONT_FACE");
    getf1(e, GL_POLYGON_OFFSET_FACTOR, 1.0, "GL_POLYGON_OFFSET_FACTOR");
    getf1(e, GL_POLYGON_OFFSET_UNITS, 2.0, "GL_POLYGON_OFFSET_UNITS");
    isen(e, GL_CULL_FACE, 1, "GL_CULL_FACE");
    isen(e, GL_POLYGON_OFFSET_FILL, 0, "GL_POLYGON_OFFSET_FILL");
    isen(e, GL_POLYGON_OFFSET_LINE, 0, "GL_POLYGON_OFFSET_LINE");
    isen(e, GL_POLYGON_STIPPLE, 0, "GL_POLYGON_STIPPLE");
    gls_clear_to(e, 0, 0, 0, 255);
    ub4(a, 255, 128, 0, 255);
    ub4(bb, 0, 128, 255, 255);
    rect(e, 2, 2, w2 - 2, e->h - 2, a);                 /* counter-clockwise: the front, filled */
    rect(e, e->w - 2, 2, w2 + 2, e->h - 2, bb);         /* clockwise: the back, culled */
    mrect(e, 2, 2, w2 - 2, e->h - 2, a, 1);
    gls_check(e, "the front filled, the back culled after the pop");
    g->PushAttrib(GL_ALL_ATTRIB_BITS & ~GL_POLYGON_BIT);
    g->CullFace(GL_FRONT);
    g->PopAttrib();
    geti(e, GL_CULL_FACE_MODE, GL_FRONT, "GL_CULL_FACE_MODE after a pop of the other groups");
    g->Disable(GL_CULL_FACE);
    g->CullFace(GL_BACK);
    g->PolygonOffset(0.0f, 0.0f);
    balanced(e);
}

/* GL_POLYGON_STIPPLE_BIT: the pattern (its enable is GL_POLYGON_BIT's) */
static void s_polygon_stipple(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLubyte stripes[128], ones[128], got[128];
    GLubyte b[4];
    int k, x, y, have, same = 1;
    double c[4];
    for (k = 0; k < 128; k++) {
        stripes[k] = (k / 4) % 2 ? 0x00 : 0xff;     /* even rows on, odd rows off */
        ones[k] = 0xff;
        got[k] = 0x5a;
    }
    err(e);
    g->PolygonStipple(stripes);
    have = works(e, "glPolygonStipple");
    g->PushAttrib(GL_POLYGON_STIPPLE_BIT);
    if (have) g->PolygonStipple(ones);
    g->Enable(GL_POLYGON_STIPPLE);
    g->Rectf(2.0f, 2.0f, 20.0f, 20.0f);
    g->PopAttrib();
    isen(e, GL_POLYGON_STIPPLE, 1, "GL_POLYGON_STIPPLE stays on (GL_POLYGON_BIT's)");
    if (!have) {
        g->Disable(GL_POLYGON_STIPPLE);
        balanced(e);
        return;
    }
    g->GetPolygonStipple(got);
    for (k = 0; k < 128; k++) same &= got[k] == stripes[k];
    gls_say(e, same, "glGetPolygonStipple", "row 0 %x, row 1 %x", got[0], got[4]);
    gls_clear_to(e, 0, 0, 0, 255);
    ub4(b, 255, 255, 128, 255);
    rect(e, 2, 2, e->w - 2, e->h - 2, b);
    for (k = 0; k < 4; k++) c[k] = b[k] / 255.0;
    for (y = 2; y < e->h - 2; y++)
        for (x = 2; x < e->w - 2; x++)
            if (y % 2 == 0) gls_m_set(e, x, y, c, 1);
    gls_check(e, "the striped pattern after the pop");
    g->Disable(GL_POLYGON_STIPPLE);
    g->PolygonStipple(ones);
    balanced(e);
}

/* GL_PIXEL_MODE_BIT: the read buffer, the transfer state, the zoom; the
 * read-back after the pop goes through the restored transfer */
static void s_pixel_mode(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLint rb = 0;
    GLenum alt;
    int have_zoom, have_xfer;
    g->GetIntegerv(GL_READ_BUFFER, &rb);
    alt = rb == GL_FRONT_LEFT ? GL_FRONT : GL_FRONT_LEFT;
    err(e);
    g->PixelZoom(2.0f, -1.0f);
    have_zoom = works(e, "glPixelZoom");
    g->PixelTransferi(GL_INDEX_SHIFT, 1);
    g->PixelTransferi(GL_INDEX_OFFSET, 3);
    have_xfer = works(e, "glPixelTransferi");
    g->PushAttrib(GL_PIXEL_MODE_BIT);
    g->ReadBuffer(alt);
    if (have_zoom) g->PixelZoom(1.0f, 1.0f);
    if (have_xfer) {
        g->PixelTransferf(GL_RED_SCALE, 0.5f);
        g->PixelTransferf(GL_GREEN_BIAS, 0.5f);
        g->PixelTransferi(GL_MAP_COLOR, GL_TRUE);
        g->PixelTransferf(GL_DEPTH_SCALE, 2.0f);
        g->PixelTransferi(GL_INDEX_SHIFT, 0);
    }
    g->PopAttrib();
    geti(e, GL_READ_BUFFER, rb, "GL_READ_BUFFER");
    if (have_zoom) {
        getf1(e, GL_ZOOM_X, 2.0, "GL_ZOOM_X");
        getf1(e, GL_ZOOM_Y, -1.0, "GL_ZOOM_Y");
    }
    if (have_xfer) {
        getf1(e, GL_RED_SCALE, 1.0, "GL_RED_SCALE");
        getf1(e, GL_GREEN_BIAS, 0.0, "GL_GREEN_BIAS");
        getf1(e, GL_DEPTH_SCALE, 1.0, "GL_DEPTH_SCALE");
        geti(e, GL_MAP_COLOR, GL_FALSE, "GL_MAP_COLOR");
        geti(e, GL_INDEX_SHIFT, 1, "GL_INDEX_SHIFT");
        geti(e, GL_INDEX_OFFSET, 3, "GL_INDEX_OFFSET");
    }
    gls_clear_to(e, 128, 64, 32, 255);
    gls_check(e, "glReadPixels after the pop: no scale, bias or map");
    g->PushAttrib(GL_ALL_ATTRIB_BITS & ~GL_PIXEL_MODE_BIT);
    g->ReadBuffer(alt);
    g->PopAttrib();
    geti(e, GL_READ_BUFFER, (GLint)alt, "GL_READ_BUFFER after a pop of the other groups");
    g->ReadBuffer((GLenum)rb);
    if (have_zoom) g->PixelZoom(1.0f, 1.0f);
    if (have_xfer) {
        g->PixelTransferi(GL_INDEX_SHIFT, 0);
        g->PixelTransferi(GL_INDEX_OFFSET, 0);
    }
    balanced(e);
}

/* GL_LIGHTING_BIT: lights (positions in eye coordinates as kept), the
 * material, the light model, the colour material, the shade model and the
 * lighting enables; a lit quad after the pop */
static void s_lighting(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLfloat green[4] = { 0, 1, 0, 1 }, blue[4] = { 0, 0, 1, 1 }, white[4] = { 1, 1, 1, 1 };
    static const GLfloat xdir[4] = { 1, 0, 0, 0 };
    static const double n[3] = { 0, 0, 1 }, amb[4] = { 0.2, 0.2, 0.2, 1 };
    double dif[4], pos[4];
    struct mlit s;
    GLfloat v[4];
    gls_lit_ortho(e);
    gls_mlit_init(&s);
    s.l[0].on = 1;
    s.l[0].pos[0] = 0.3; s.l[0].pos[1] = 0.4; s.l[0].pos[2] = 1.0; s.l[0].pos[3] = 0.0;
    s.l[0].dif[0] = 0.9; s.l[0].dif[1] = 0.7; s.l[0].dif[2] = 0.5; s.l[0].dif[3] = 1;
    s.mdif[0] = 0.8; s.mdif[1] = 0.9; s.mdif[2] = 0.6; s.mdif[3] = 1;
    gls_clear_to(e, 0, 0, 0, 255);
    gls_mlit_apply(e, &s);              /* lighting on, LIGHT0 */
    g->PushAttrib(GL_LIGHTING_BIT);
    g->Lightfv(GL_LIGHT0, GL_DIFFUSE, green);
    g->Rotatef(90.0f, 0.0f, 1.0f, 0.0f);    /* the modelview is not the group's */
    g->Lightfv(GL_LIGHT0, GL_POSITION, xdir);
    g->Materialfv(GL_FRONT_AND_BACK, GL_DIFFUSE, blue);
    g->LightModelfv(GL_LIGHT_MODEL_AMBIENT, white);
    g->ShadeModel(GL_FLAT);
    g->ColorMaterial(GL_FRONT, GL_EMISSION);
    g->Enable(GL_COLOR_MATERIAL);
    g->Disable(GL_LIGHT0);
    g->Enable(GL_LIGHT1);
    g->Rectf(-10.0f, -10.0f, 10.0f, 10.0f);
    g->PopAttrib();
    g->LoadIdentity();
    gls_clear_to(e, 0, 0, 0, 255);
    isen(e, GL_LIGHTING, 1, "GL_LIGHTING");
    isen(e, GL_LIGHT0, 1, "GL_LIGHT0");
    isen(e, GL_LIGHT1, 0, "GL_LIGHT1");
    isen(e, GL_COLOR_MATERIAL, 0, "GL_COLOR_MATERIAL");
    geti(e, GL_SHADE_MODEL, GL_SMOOTH, "GL_SHADE_MODEL");
    geti(e, GL_COLOR_MATERIAL_FACE, GL_FRONT_AND_BACK, "GL_COLOR_MATERIAL_FACE");
    geti(e, GL_COLOR_MATERIAL_PARAMETER, GL_AMBIENT_AND_DIFFUSE, "GL_COLOR_MATERIAL_PARAMETER");
    getf(e, GL_LIGHT_MODEL_AMBIENT, 4, amb, "GL_LIGHT_MODEL_AMBIENT");
    {
        int k, ok = 1;
        g->GetLightfv(GL_LIGHT0, GL_DIFFUSE, v);
        for (k = 0; k < 4; k++) dif[k] = s.l[0].dif[k], ok &= near(v[k], dif[k]);
        gls_say(e, ok, "GL_LIGHT0's GL_DIFFUSE", "%d %d %d (thousandths)", (int)(v[0] * 1000), (int)(v[1] * 1000),
                (int)(v[2] * 1000));
        ok = 1;
        g->GetLightfv(GL_LIGHT0, GL_POSITION, v);
        for (k = 0; k < 4; k++) pos[k] = s.l[0].pos[k], ok &= near(v[k], pos[k]);
        gls_say(e, ok, "GL_LIGHT0's GL_POSITION (eye coordinates as kept)", "%d %d %d %d (thousandths)",
                (int)(v[0] * 1000), (int)(v[1] * 1000), (int)(v[2] * 1000), (int)(v[3] * 1000));
        ok = 1;
        g->GetMaterialfv(GL_FRONT, GL_DIFFUSE, v);
        for (k = 0; k < 4; k++) ok &= near(v[k], s.mdif[k]);
        gls_say(e, ok, "the front material's GL_DIFFUSE", "%d %d %d (thousandths)", (int)(v[0] * 1000),
                (int)(v[1] * 1000), (int)(v[2] * 1000));
    }
    gls_lit_quad(e, &s, 2 - e->w * 0.5, 2 - e->h * 0.5, e->w * 0.5 - 2, e->h * 0.5 - 2, -20.0, n);
    gls_lit_off(e);
    gls_check(e, "the lit quad after the pop");
    g->PushAttrib(GL_ALL_ATTRIB_BITS & ~GL_LIGHTING_BIT);
    g->ShadeModel(GL_FLAT);
    g->PopAttrib();
    geti(e, GL_SHADE_MODEL, GL_FLAT, "GL_SHADE_MODEL after a pop of the other groups");
    g->ShadeModel(GL_SMOOTH);
    balanced(e);
}

/* GL_FOG_BIT: the fog's mode, range, density, colour, index and enable;
 * a fogged quad after the pop */
static void s_fog(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLfloat black[4] = { 0, 0, 0, 0 }, red[4] = { 1, 0, 0, 1 };
    static const double fogc[4] = { 0, 0, 0, 0 };
    double c[4] = { 0.5, 0.5, 0.5, 1.0 };
    int x, y;
    g->MatrixMode(GL_PROJECTION);
    g->LoadIdentity();
    g->Ortho(0.0, e->w, 0.0, e->h, -1.0, 10.0);
    g->MatrixMode(GL_MODELVIEW);
    g->Enable(GL_FOG);
    g->Fogi(GL_FOG_MODE, GL_LINEAR);
    g->Fogf(GL_FOG_START, 2.0f);
    g->Fogf(GL_FOG_END, 6.0f);
    g->Fogf(GL_FOG_DENSITY, 0.25f);
    g->Fogf(GL_FOG_INDEX, 2.0f);
    g->Fogfv(GL_FOG_COLOR, black);
    g->PushAttrib(GL_FOG_BIT);
    g->Fogi(GL_FOG_MODE, GL_EXP);
    g->Fogf(GL_FOG_START, 0.0f);
    g->Fogf(GL_FOG_END, 1.0f);
    g->Fogf(GL_FOG_DENSITY, 1.0f);
    g->Fogf(GL_FOG_INDEX, 0.0f);
    g->Fogfv(GL_FOG_COLOR, red);
    g->Rectf(2.0f, 2.0f, 20.0f, 20.0f);
    g->Disable(GL_FOG);
    g->Rectf(2.0f, 2.0f, 20.0f, 20.0f);
    g->PopAttrib();
    isen(e, GL_FOG, 1, "GL_FOG");
    geti(e, GL_FOG_MODE, GL_LINEAR, "GL_FOG_MODE");
    getf1(e, GL_FOG_START, 2.0, "GL_FOG_START");
    getf1(e, GL_FOG_END, 6.0, "GL_FOG_END");
    getf1(e, GL_FOG_DENSITY, 0.25, "GL_FOG_DENSITY");
    getf1(e, GL_FOG_INDEX, 2.0, "GL_FOG_INDEX");
    getf(e, GL_FOG_COLOR, 4, fogc, "GL_FOG_COLOR");
    /* white at eye distance 4 in [2, 6]: half fog colour (3.10) */
    gls_clear_to(e, 0, 0, 0, 255);
    g->Color4ub(255, 255, 255, 255);
    g->Begin(GL_QUADS);
    g->Vertex3f(2.0f, 2.0f, -4.0f);
    g->Vertex3f((GLfloat)(e->w - 2), 2.0f, -4.0f);
    g->Vertex3f((GLfloat)(e->w - 2), (GLfloat)(e->h - 2), -4.0f);
    g->Vertex3f(2.0f, (GLfloat)(e->h - 2), -4.0f);
    g->End();
    for (y = 2; y < e->h - 2; y++)
        for (x = 2; x < e->w - 2; x++) gls_m_set(e, x, y, c, 2);
    gls_check(e, "linear fog from 2 to 6 at distance 4 after the pop");
    g->PushAttrib(GL_ALL_ATTRIB_BITS & ~GL_FOG_BIT);
    g->Fogf(GL_FOG_END, 8.0f);
    g->PopAttrib();
    getf1(e, GL_FOG_END, 8.0, "GL_FOG_END after a pop of the other groups");
    g->Disable(GL_FOG);
    g->Fogf(GL_FOG_INDEX, 0.0f);        /* (scenes.c's reset sets the rest of the fog) */
    balanced(e);
}

/* GL_DEPTH_BUFFER_BIT: the function, the mask, the clear value, the test */
static void s_depth_buffer(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLubyte a[4], b[4];
    GLboolean m = GL_FALSE;
    int w2 = e->w / 2;
    g->Enable(GL_DEPTH_TEST);
    g->DepthFunc(GL_LESS);
    g->DepthMask(GL_TRUE);
    g->ClearDepth(0.75);
    g->PushAttrib(GL_DEPTH_BUFFER_BIT);
    g->DepthFunc(GL_NEVER);
    g->DepthMask(GL_FALSE);
    g->ClearDepth(0.125);
    g->Rectf(2.0f, 2.0f, 20.0f, 20.0f);
    g->Disable(GL_DEPTH_TEST);
    g->Rectf(2.0f, 2.0f, 20.0f, 20.0f);
    g->PopAttrib();
    isen(e, GL_DEPTH_TEST, 1, "GL_DEPTH_TEST");
    geti(e, GL_DEPTH_FUNC, GL_LESS, "GL_DEPTH_FUNC");
    getf1(e, GL_DEPTH_CLEAR_VALUE, 0.75, "GL_DEPTH_CLEAR_VALUE");
    g->GetBooleanv(GL_DEPTH_WRITEMASK, &m);
    gls_say(e, m == GL_TRUE, "GL_DEPTH_WRITEMASK", "%d", m);
    if (e->dbits) {
        /* the clear to 0.75; window z 0.5 passes LESS and writes, 0.625 on
         * it then fails, 0.875 fails against the clear */
        gls_zs_projection(e);
        gls_clear_to(e, 0, 0, 0, 255);
        g->Clear(GL_DEPTH_BUFFER_BIT);
        ub4(a, 255, 128, 0, 255);
        ub4(b, 0, 128, 255, 255);
        g->Color4ub(a[0], a[1], a[2], a[3]);
        gls_zquad(e, 2, 2, w2 - 2, e->h - 2, 0.5, 0.5);
        g->Color4ub(b[0], b[1], b[2], b[3]);
        gls_zquad(e, 2, 2, w2 - 2, e->h - 2, 0.625, 0.625);
        gls_zquad(e, w2 + 2, 2, e->w - 2, e->h - 2, 0.875, 0.875);
        mrect(e, 2, 2, w2 - 2, e->h - 2, a, 1);
        gls_check(e, "the depth test after the pop: LESS, written, cleared to 0.75");
    }
    g->PushAttrib(GL_ALL_ATTRIB_BITS & ~GL_DEPTH_BUFFER_BIT);
    g->DepthFunc(GL_GEQUAL);
    g->PopAttrib();
    geti(e, GL_DEPTH_FUNC, GL_GEQUAL, "GL_DEPTH_FUNC after a pop of the other groups");
    g->Disable(GL_DEPTH_TEST);
    g->DepthFunc(GL_LESS);
    g->ClearDepth(1.0);
    balanced(e);
}

/* GL_ACCUM_BUFFER_BIT: the accumulation buffer's clear value (E2: kept
 * and answered, no buffer) */
static void s_accum_buffer(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const double want[4] = { 0.25, 0.5, 0.75, 1.0 }, other[4] = { 0, 0, 0, 0.5 };
    int have;
    err(e);
    g->ClearAccum(0.25f, 0.5f, 0.75f, 1.0f);
    have = works(e, "glClearAccum");
    g->PushAttrib(GL_ACCUM_BUFFER_BIT);
    if (have) g->ClearAccum(0.0f, 0.0f, 0.0f, 0.0f);
    g->PopAttrib();
    gls_expect_error(e, GL_NO_ERROR, "glPushAttrib/glPopAttrib(GL_ACCUM_BUFFER_BIT)");
    if (have) {
        getf(e, GL_ACCUM_CLEAR_VALUE, 4, want, "GL_ACCUM_CLEAR_VALUE");
        g->PushAttrib(GL_ALL_ATTRIB_BITS & ~GL_ACCUM_BUFFER_BIT);
        g->ClearAccum(0.0f, 0.0f, 0.0f, 0.5f);
        g->PopAttrib();
        getf(e, GL_ACCUM_CLEAR_VALUE, 4, other, "GL_ACCUM_CLEAR_VALUE after a pop of the other groups");
        g->ClearAccum(0.0f, 0.0f, 0.0f, 0.0f);
    }
    balanced(e);
}

/* GL_STENCIL_BUFFER_BIT: the function, reference, masks, operations,
 * clear value and the test */
static void s_stencil_buffer(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLubyte a[4], b[4];
    g->Enable(GL_STENCIL_TEST);
    g->StencilFunc(GL_EQUAL, 1, 0xff);
    g->StencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    g->StencilMask(0xff);
    g->ClearStencil(1);
    g->PushAttrib(GL_STENCIL_BUFFER_BIT);
    g->StencilFunc(GL_NEVER, 0, 0x0f);
    g->StencilOp(GL_INCR, GL_INCR, GL_INCR);
    g->StencilMask(0);
    g->ClearStencil(0);
    g->Rectf(2.0f, 2.0f, 20.0f, 20.0f);
    g->Disable(GL_STENCIL_TEST);
    g->StencilFunc(GL_ALWAYS, 0, 0x0f);
    g->Rectf(2.0f, 2.0f, 20.0f, 20.0f);
    g->PopAttrib();
    isen(e, GL_STENCIL_TEST, 1, "GL_STENCIL_TEST");
    geti(e, GL_STENCIL_FUNC, GL_EQUAL, "GL_STENCIL_FUNC");
    geti(e, GL_STENCIL_REF, 1, "GL_STENCIL_REF");
    geti(e, GL_STENCIL_VALUE_MASK, 0xff, "GL_STENCIL_VALUE_MASK");
    geti(e, GL_STENCIL_WRITEMASK, 0xff, "GL_STENCIL_WRITEMASK");
    geti(e, GL_STENCIL_FAIL, GL_KEEP, "GL_STENCIL_FAIL");
    geti(e, GL_STENCIL_PASS_DEPTH_FAIL, GL_KEEP, "GL_STENCIL_PASS_DEPTH_FAIL");
    geti(e, GL_STENCIL_PASS_DEPTH_PASS, GL_KEEP, "GL_STENCIL_PASS_DEPTH_PASS");
    geti(e, GL_STENCIL_CLEAR_VALUE, 1, "GL_STENCIL_CLEAR_VALUE");
    if (e->sbits) {
        /* the clear to 1 (the write mask back), EQUAL 1 passes, KEEP: the
         * second rectangle passes too */
        gls_clear_to(e, 0, 0, 0, 255);
        g->Clear(GL_STENCIL_BUFFER_BIT);
        ub4(a, 255, 128, 0, 255);
        ub4(b, 0, 128, 255, 255);
        rect(e, 2, 2, e->w - 2, e->h - 2, a);
        rect(e, 2, 2, e->w / 2, e->h - 2, b);
        mrect(e, 2, 2, e->w - 2, e->h - 2, a, 1);
        mrect(e, 2, 2, e->w / 2, e->h - 2, b, 1);
        gls_check(e, "the stencil test after the pop: EQUAL 1, KEEP, cleared to 1");
    }
    g->PushAttrib(GL_ALL_ATTRIB_BITS & ~GL_STENCIL_BUFFER_BIT);
    g->ClearStencil(7);
    g->PopAttrib();
    geti(e, GL_STENCIL_CLEAR_VALUE, 7, "GL_STENCIL_CLEAR_VALUE after a pop of the other groups");
    g->Disable(GL_STENCIL_TEST);
    g->ClearStencil(0);
    balanced(e);
}

/* GL_VIEWPORT_BIT: the viewport and the depth range */
static void s_viewport(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const double dr[2] = { 0.25, 0.75 };
    GLint vp[4] = { 0, 0, 0, 0 };
    GLubyte b[4];
    g->MatrixMode(GL_PROJECTION);
    g->LoadIdentity();
    g->MatrixMode(GL_MODELVIEW);
    g->Viewport(7, 5, 30, 20);
    g->DepthRange(0.25, 0.75);
    g->PushAttrib(GL_VIEWPORT_BIT);
    g->Viewport(0, 0, e->w, e->h);
    g->DepthRange(0.0, 1.0);
    g->Rectf(-1.0f, -1.0f, 1.0f, 1.0f);
    g->PopAttrib();
    g->GetIntegerv(GL_VIEWPORT, vp);
    gls_say(e, vp[0] == 7 && vp[1] == 5 && vp[2] == 30 && vp[3] == 20, "GL_VIEWPORT", "%d %d %d %d", vp[0], vp[1], vp[2],
            vp[3]);
    getf(e, GL_DEPTH_RANGE, 2, dr, "GL_DEPTH_RANGE");
    gls_clear_to(e, 0, 0, 64, 255);
    ub4(b, 255, 255, 0, 255);
    rect(e, -1, -1, 1, 1, b);           /* NDC's square: the viewport exactly */
    mrect(e, 7, 5, 37, 25, b, 1);
    gls_check(e, "the viewport 7,5 30x20 after the pop");
    g->PushAttrib(GL_ALL_ATTRIB_BITS & ~GL_VIEWPORT_BIT);
    g->Viewport(1, 2, 3, 4);
    g->PopAttrib();
    g->GetIntegerv(GL_VIEWPORT, vp);
    gls_say(e, vp[0] == 1 && vp[1] == 2 && vp[2] == 3 && vp[3] == 4, "GL_VIEWPORT after a pop of the other groups",
            "%d %d %d %d", vp[0], vp[1], vp[2], vp[3]);
    g->Viewport(0, 0, e->w, e->h);
    g->DepthRange(0.0, 1.0);
    balanced(e);
}

/* GL_TRANSFORM_BIT: the matrix mode, the clip planes and their enables,
 * GL_NORMALIZE (the matrices are not part of it) */
static void s_transform(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    int xc = e->w / 2;
    GLdouble p0[4], p1[4] = { 1, 0, 0, -4 }, got[4];
    GLubyte b[4];
    p0[0] = -1; p0[1] = 0; p0[2] = 0; p0[3] = xc;   /* x <= xc */
    g->MatrixMode(GL_MODELVIEW);
    g->ClipPlane(GL_CLIP_PLANE0, p0);
    g->Enable(GL_CLIP_PLANE0);
    g->Enable(GL_NORMALIZE);
    g->PushAttrib(GL_TRANSFORM_BIT);
    g->Translatef(10.0f, 0.0f, 0.0f);
    g->ClipPlane(GL_CLIP_PLANE0, p1);
    g->ClipPlane(GL_CLIP_PLANE1, p1);
    g->Disable(GL_CLIP_PLANE0);
    g->Enable(GL_CLIP_PLANE1);
    g->Disable(GL_NORMALIZE);
    g->MatrixMode(GL_PROJECTION);
    g->Rectf(2.0f, 2.0f, 20.0f, 20.0f);
    g->PopAttrib();
    geti(e, GL_MATRIX_MODE, GL_MODELVIEW, "GL_MATRIX_MODE");
    g->LoadIdentity();                  /* the modelview: back to the identity */
    isen(e, GL_CLIP_PLANE0, 1, "GL_CLIP_PLANE0");
    isen(e, GL_CLIP_PLANE1, 0, "GL_CLIP_PLANE1");
    isen(e, GL_NORMALIZE, 1, "GL_NORMALIZE");
    got[0] = got[1] = got[2] = got[3] = -12345;
    g->GetClipPlane(GL_CLIP_PLANE0, got);
    gls_say(e, got[0] == -1 && got[1] == 0 && got[2] == 0 && got[3] == xc, "GL_CLIP_PLANE0 (eye coordinates as kept)",
            "%d %d %d %d", (int)got[0], (int)got[1], (int)got[2], (int)got[3]);
    gls_clear_to(e, 0, 0, 0, 255);
    ub4(b, 128, 255, 0, 255);
    rect(e, 0, 0, e->w, e->h, b);
    mrect(e, 0, 0, xc, e->h, b, 1);
    gls_check(e, "clipped to x <= w/2 after the pop");
    g->PushAttrib(GL_ALL_ATTRIB_BITS & ~GL_TRANSFORM_BIT);
    g->MatrixMode(GL_TEXTURE);
    g->PopAttrib();
    geti(e, GL_MATRIX_MODE, GL_TEXTURE, "GL_MATRIX_MODE after a pop of the other groups");
    g->MatrixMode(GL_MODELVIEW);
    g->Disable(GL_CLIP_PLANE0);
    g->Disable(GL_NORMALIZE);
    balanced(e);
}

/* GL_ENABLE_BIT: every GL 1.1 enable back; a scissored, culled, blended
 * picture after the pop */
static void s_enable(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLenum caps[] = {
        GL_ALPHA_TEST, GL_AUTO_NORMAL, GL_BLEND, GL_CLIP_PLANE0, GL_CLIP_PLANE1, GL_CLIP_PLANE2, GL_CLIP_PLANE3,
        GL_CLIP_PLANE4, GL_CLIP_PLANE5, GL_COLOR_MATERIAL, GL_CULL_FACE, GL_DEPTH_TEST, GL_DITHER, GL_FOG, GL_LIGHT0,
        GL_LIGHT1, GL_LIGHT2, GL_LIGHT3, GL_LIGHT4, GL_LIGHT5, GL_LIGHT6, GL_LIGHT7, GL_LIGHTING, GL_LINE_SMOOTH,
        GL_LINE_STIPPLE, GL_COLOR_LOGIC_OP, GL_INDEX_LOGIC_OP, GL_MAP1_COLOR_4, GL_MAP1_INDEX, GL_MAP1_NORMAL,
        GL_MAP1_TEXTURE_COORD_1, GL_MAP1_TEXTURE_COORD_2, GL_MAP1_TEXTURE_COORD_3, GL_MAP1_TEXTURE_COORD_4,
        GL_MAP1_VERTEX_3, GL_MAP1_VERTEX_4, GL_MAP2_COLOR_4, GL_MAP2_INDEX, GL_MAP2_NORMAL, GL_MAP2_TEXTURE_COORD_1,
        GL_MAP2_TEXTURE_COORD_2, GL_MAP2_TEXTURE_COORD_3, GL_MAP2_TEXTURE_COORD_4, GL_MAP2_VERTEX_3, GL_MAP2_VERTEX_4,
        GL_NORMALIZE, GL_POINT_SMOOTH, GL_POLYGON_OFFSET_FILL, GL_POLYGON_OFFSET_LINE, GL_POLYGON_OFFSET_POINT,
        GL_POLYGON_SMOOTH, GL_POLYGON_STIPPLE, GL_SCISSOR_TEST, GL_STENCIL_TEST, GL_TEXTURE_1D, GL_TEXTURE_2D,
        GL_TEXTURE_GEN_S, GL_TEXTURE_GEN_T, GL_TEXTURE_GEN_R, GL_TEXTURE_GEN_Q };
    unsigned i, n = sizeof caps / sizeof caps[0], wrong = 0, first = 0, lights = 0;
    GLubyte a[4], b[4], both[4];
    int x0 = 6, y0 = 4, x1 = e->w - 10, y1 = e->h - 8;
    for (i = 0; i < n; i++) g->Enable(caps[i]);
    g->PushAttrib(GL_ENABLE_BIT);
    for (i = 0; i < n; i++) g->Disable(caps[i]);
    g->PopAttrib();
    for (i = 0; i < n; i++) {
        if (g->IsEnabled(caps[i]) == GL_TRUE) continue;
        if (caps[i] >= GL_LIGHT0 && caps[i] <= GL_LIGHT7) lights++;
        else if (!wrong++) first = caps[i];
    }
    gls_say(e, !wrong, "every GL 1.1 enable but the lights back", "%u of %u off, the first 0x%x", wrong, n - 8, first);
    /* apart: Mesa's pop_enable_group keeps the light enables and does not
     * put them back (GL 1.1 table 6.10: lighting/enable) */
    gls_say(e, !lights, "GL_LIGHT0 .. GL_LIGHT7 back", "%u of 8 off", lights);
    for (i = 0; i < n; i++) g->Disable(caps[i]);
    gls_expect_error(e, GL_NO_ERROR, "glEnable/glDisable of every GL 1.1 enable");
    /* the picture: the scissor test, culling, blending ONE + ONE */
    g->Scissor(x0, y0, x1 - x0, y1 - y0);
    g->Enable(GL_SCISSOR_TEST);
    g->Enable(GL_CULL_FACE);
    g->Enable(GL_BLEND);
    g->BlendFunc(GL_ONE, GL_ONE);
    g->PushAttrib(GL_ENABLE_BIT);
    g->Disable(GL_SCISSOR_TEST);
    g->Disable(GL_CULL_FACE);
    g->Disable(GL_BLEND);
    g->Rectf(2.0f, 2.0f, 20.0f, 20.0f);
    gls_clear_to(e, 0, 0, 128, 255);    /* the whole drawable: the scissor test is off */
    g->PopAttrib();
    ub4(a, 128, 0, 0, 255);
    ub4(b, 0, 128, 0, 255);
    ub4(both, 128, 0, 128, 255);
    rect(e, 0, 0, e->w, e->h, a);       /* the front: blended in the box */
    rect(e, e->w, 0, 0, e->h, b);       /* the back: culled */
    mrect(e, x0, y0, x1, y1, both, 1);
    gls_check(e, "scissored, culled and blended after the pop");
    g->Disable(GL_SCISSOR_TEST);
    g->Disable(GL_CULL_FACE);
    g->Disable(GL_BLEND);
    g->BlendFunc(GL_ONE, GL_ZERO);
    g->Scissor(0, 0, e->w, e->h);
    balanced(e);
}

/* GL_COLOR_BUFFER_BIT: the clear colour, alpha test, blending, the colour
 * mask, the draw buffer, the logic op, dithering, the index mask and clear
 * value */
static void s_color_buffer(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const double cc[4] = { 0, 128 / 255.0, 0, 1 };
    GLint db = 0, rb = 0;
    GLboolean m[4] = { 0, 0, 0, 0 };
    GLubyte x[4], pass[4], fail[4];
    int w2 = e->w / 2, have_logic, have_index;
    g->GetIntegerv(GL_DRAW_BUFFER, &db);
    gls_clear_to(e, 0, 0, 0, 255);
    g->ClearColor(0.0f, 128 / 255.0f, 0.0f, 1.0f);
    g->ColorMask(GL_TRUE, GL_TRUE, GL_FALSE, GL_TRUE);
    g->Enable(GL_BLEND);
    g->BlendFunc(GL_ONE, GL_ONE);
    g->Enable(GL_ALPHA_TEST);
    g->AlphaFunc(GL_GREATER, 0.5f);
    err(e);
    g->LogicOp(GL_COPY);
    have_logic = works(e, "glLogicOp");
    g->ClearIndex(2.0f);
    g->IndexMask(0x0f);
    have_index = works(e, "glClearIndex, glIndexMask");
    g->PushAttrib(GL_COLOR_BUFFER_BIT);
    g->ClearColor(1.0f, 0.0f, 0.0f, 1.0f);
    g->ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    g->Clear(GL_COLOR_BUFFER_BIT);      /* red everywhere */
    g->Disable(GL_BLEND);
    g->BlendFunc(GL_SRC_ALPHA, GL_ZERO);
    g->Disable(GL_ALPHA_TEST);
    g->AlphaFunc(GL_ALWAYS, 0.0f);
    g->Enable(GL_DITHER);
    if (have_logic) {
        g->LogicOp(GL_XOR);
        g->Enable(GL_COLOR_LOGIC_OP);
    }
    if (have_index) {
        g->ClearIndex(0.0f);
        g->IndexMask(~0u);
    }
    ub4(x, 255, 255, 255, 255);
    rect(e, 2, 2, 20, 20, x);           /* blue 255 there (copied, or XORed onto the red) */
    g->PopAttrib();
    getf(e, GL_COLOR_CLEAR_VALUE, 4, cc, "GL_COLOR_CLEAR_VALUE");
    g->GetBooleanv(GL_COLOR_WRITEMASK, m);
    gls_say(e, m[0] && m[1] && !m[2] && m[3], "GL_COLOR_WRITEMASK", "%d %d %d %d", m[0], m[1], m[2], m[3]);
    geti(e, GL_BLEND_SRC, GL_ONE, "GL_BLEND_SRC");
    geti(e, GL_BLEND_DST, GL_ONE, "GL_BLEND_DST");
    geti(e, GL_ALPHA_TEST_FUNC, GL_GREATER, "GL_ALPHA_TEST_FUNC");
    getf1(e, GL_ALPHA_TEST_REF, 0.5, "GL_ALPHA_TEST_REF");
    isen(e, GL_BLEND, 1, "GL_BLEND");
    isen(e, GL_ALPHA_TEST, 1, "GL_ALPHA_TEST");
    isen(e, GL_DITHER, 0, "GL_DITHER");
    isen(e, GL_COLOR_LOGIC_OP, 0, "GL_COLOR_LOGIC_OP");
    if (have_logic) geti(e, GL_LOGIC_OP_MODE, GL_COPY, "GL_LOGIC_OP_MODE");
    if (have_index) {
        getf1(e, GL_INDEX_CLEAR_VALUE, 2.0, "GL_INDEX_CLEAR_VALUE");
        geti(e, GL_INDEX_WRITEMASK, 0x0f, "GL_INDEX_WRITEMASK");
    }
    /* the clear writes red, green and alpha; blue is masked: 0 from the
     * red clear, 255 where the white rectangle went. A rectangle that
     * passes the alpha test adds its red and leaves blue, one that fails
     * leaves the clear */
    g->Clear(GL_COLOR_BUFFER_BIT);
    ub4(x, 0, 128, 0, 255);
    mrect(e, 0, 0, e->w, e->h, x, 1);
    ub4(pass, 128, 0, 255, 255);
    ub4(fail, 128, 0, 255, 64);
    rect(e, 2, 2, w2 - 2, e->h - 2, pass);
    rect(e, w2 + 2, 2, e->w - 2, e->h - 2, fail);
    ub4(x, 128, 128, 0, 255);
    mrect(e, 2, 2, w2 - 2, e->h - 2, x, 1);
    ub4(x, 128, 128, 255, 255);
    mrect(e, 2, 2, 20, 20, x, 1);
    gls_check(e, "masked clear, alpha test and blending after the pop");
    g->PushAttrib(GL_ALL_ATTRIB_BITS & ~GL_COLOR_BUFFER_BIT);
    g->BlendFunc(GL_ZERO, GL_SRC_COLOR);
    g->PopAttrib();
    geti(e, GL_BLEND_SRC, GL_ZERO, "GL_BLEND_SRC after a pop of the other groups");
    g->ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    g->Disable(GL_BLEND);
    g->Disable(GL_ALPHA_TEST);
    g->BlendFunc(GL_ONE, GL_ZERO);
    g->AlphaFunc(GL_ALWAYS, 0.0f);
    /* the draw buffer: GL_NONE under the push, drawn into after the pop,
     * read from the draw buffer (gl-ref's pbuffer draws to GL_BACK and
     * reads GL_FRONT: one buffer until a glDrawBuffer, two after) */
    g->PushAttrib(GL_COLOR_BUFFER_BIT);
    g->DrawBuffer(GL_NONE);
    g->Rectf(2.0f, 2.0f, 20.0f, 20.0f);
    g->PopAttrib();
    geti(e, GL_DRAW_BUFFER, db, "GL_DRAW_BUFFER");
    gls_clear_to(e, 0, 0, 0, 255);
    ub4(x, 255, 128, 0, 255);
    rect(e, 4, 4, w2, e->h - 4, x);
    mrect(e, 4, 4, w2, e->h - 4, x, 1);
    g->GetIntegerv(GL_READ_BUFFER, &rb);
    g->ReadBuffer((GLenum)db);
    gls_check(e, "drawn after a pop over glDrawBuffer(GL_NONE)");
    g->ReadBuffer((GLenum)rb);
    g->ClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    if (have_index) {
        g->ClearIndex(0.0f);
        g->IndexMask(~0u);
    }
    balanced(e);
}

/* GL_HINT_BIT: the five hints */
static void s_hint(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLenum t[5] = { GL_PERSPECTIVE_CORRECTION_HINT, GL_POINT_SMOOTH_HINT, GL_LINE_SMOOTH_HINT,
                                 GL_POLYGON_SMOOTH_HINT, GL_FOG_HINT };
    static const GLenum a[5] = { GL_NICEST, GL_FASTEST, GL_NICEST, GL_FASTEST, GL_NICEST };
    static const char *const name[5] = { "GL_PERSPECTIVE_CORRECTION_HINT", "GL_POINT_SMOOTH_HINT", "GL_LINE_SMOOTH_HINT",
                                         "GL_POLYGON_SMOOTH_HINT", "GL_FOG_HINT" };
    int k;
    for (k = 0; k < 5; k++) g->Hint(t[k], a[k]);
    g->PushAttrib(GL_HINT_BIT);
    for (k = 0; k < 5; k++) g->Hint(t[k], GL_DONT_CARE);
    g->PopAttrib();
    for (k = 0; k < 5; k++) geti(e, t[k], (GLint)a[k], name[k]);
    g->PushAttrib(GL_ALL_ATTRIB_BITS & ~GL_HINT_BIT);
    g->Hint(GL_FOG_HINT, GL_FASTEST);
    g->PopAttrib();
    geti(e, GL_FOG_HINT, GL_FASTEST, "GL_FOG_HINT after a pop of the other groups");
    for (k = 0; k < 5; k++) g->Hint(t[k], GL_DONT_CARE);
    balanced(e);
}

/* GL_EVAL_BIT: the map enables, GL_AUTO_NORMAL, the grids */
static void s_eval(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const double d1[2] = { 0.25, 0.75 }, d2[4] = { 0, 1, 0.5, 1 };
    int have;
    g->Enable(GL_MAP1_VERTEX_3);
    g->Enable(GL_MAP2_COLOR_4);
    g->Enable(GL_AUTO_NORMAL);
    err(e);
    g->MapGrid1f(4, 0.25f, 0.75f);
    g->MapGrid2f(3, 0.0f, 1.0f, 5, 0.5f, 1.0f);
    have = works(e, "glMapGrid");
    g->PushAttrib(GL_EVAL_BIT);
    g->Disable(GL_MAP1_VERTEX_3);
    g->Disable(GL_MAP2_COLOR_4);
    g->Disable(GL_AUTO_NORMAL);
    g->Enable(GL_MAP1_NORMAL);
    if (have) {
        g->MapGrid1f(1, 0.0f, 1.0f);
        g->MapGrid2f(1, 0.0f, 1.0f, 1, 0.0f, 1.0f);
    }
    g->PopAttrib();
    isen(e, GL_MAP1_VERTEX_3, 1, "GL_MAP1_VERTEX_3");
    isen(e, GL_MAP2_COLOR_4, 1, "GL_MAP2_COLOR_4");
    isen(e, GL_AUTO_NORMAL, 1, "GL_AUTO_NORMAL");
    isen(e, GL_MAP1_NORMAL, 0, "GL_MAP1_NORMAL");
    if (have) {
        geti(e, GL_MAP1_GRID_SEGMENTS, 4, "GL_MAP1_GRID_SEGMENTS");
        getf(e, GL_MAP1_GRID_DOMAIN, 2, d1, "GL_MAP1_GRID_DOMAIN");
        geti2(e, GL_MAP2_GRID_SEGMENTS, 3, 5, "GL_MAP2_GRID_SEGMENTS");
        getf(e, GL_MAP2_GRID_DOMAIN, 4, d2, "GL_MAP2_GRID_DOMAIN");
        g->PushAttrib(GL_ALL_ATTRIB_BITS & ~GL_EVAL_BIT);
        g->MapGrid1f(2, 0.0f, 1.0f);
        g->PopAttrib();
        geti(e, GL_MAP1_GRID_SEGMENTS, 2, "GL_MAP1_GRID_SEGMENTS after a pop of the other groups");
        g->MapGrid1f(1, 0.0f, 1.0f);
        g->MapGrid2f(1, 0.0f, 1.0f, 1, 0.0f, 1.0f);
    }
    g->Disable(GL_MAP1_VERTEX_3);
    g->Disable(GL_MAP2_COLOR_4);
    g->Disable(GL_AUTO_NORMAL);
    balanced(e);
}

/* GL_LIST_BIT: the list base */
static void s_list(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    int have;
    err(e);
    g->ListBase(10);
    have = works(e, "glListBase");
    g->PushAttrib(GL_LIST_BIT);
    if (have) g->ListBase(20);
    g->PopAttrib();
    gls_expect_error(e, GL_NO_ERROR, "glPushAttrib/glPopAttrib(GL_LIST_BIT)");
    if (have) {
        geti(e, GL_LIST_BASE, 10, "GL_LIST_BASE");
        g->PushAttrib(GL_ALL_ATTRIB_BITS & ~GL_LIST_BIT);
        g->ListBase(30);
        g->PopAttrib();
        geti(e, GL_LIST_BASE, 30, "GL_LIST_BASE after a pop of the other groups");
        g->ListBase(0);
    }
    balanced(e);
}

/* GL_TEXTURE_BIT: bindings, the bound objects' parameters, environments,
 * enables and coordinate generation of each unit, the active unit; a
 * texture drawn nearest after the pop */
static void s_texture(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLubyte tx[16], one[16], q[4][4];
    GLuint t[2];
    GLint v = 0;
    double c[4];
    int k, x0 = 4, y0 = 4, x1 = 36, y1 = 36, mt = e->ext.ActiveTextureARB != NULL;
    for (k = 0; k < 4; k++) {
        gls_colour_of(k + 1, c, q[k]);
        tx[4 * k] = q[k][0]; tx[4 * k + 1] = q[k][1]; tx[4 * k + 2] = q[k][2]; tx[4 * k + 3] = q[k][3];
        one[4 * k] = 255; one[4 * k + 1] = 255; one[4 * k + 2] = 255; one[4 * k + 3] = 255;
    }
    g->GenTextures(2, t);
    g->BindTexture(GL_TEXTURE_2D, t[1]);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, one);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    if (mt) {                           /* unit 1: t[1], GL_DECAL, not enabled */
        e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
        g->BindTexture(GL_TEXTURE_2D, t[1]);
        g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_DECAL);
        e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
    }
    g->BindTexture(GL_TEXTURE_2D, t[0]);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, tx);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    g->Enable(GL_TEXTURE_2D);
    g->PushAttrib(GL_TEXTURE_BIT);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);   /* t[0]'s, bound at the push */
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
    g->BindTexture(GL_TEXTURE_2D, t[1]);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);   /* t[1]'s: not bound at the push */
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    g->TexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    g->Enable(GL_TEXTURE_GEN_S);
    if (mt) {
        e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
        g->BindTexture(GL_TEXTURE_2D, 0);
        g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    }
    gls_tquad(e, x0, y0, x1, y1, 0, 0, 1, 1);
    if (mt) e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
    g->Disable(GL_TEXTURE_2D);
    gls_tquad(e, x0, y0, x1, y1, 0, 0, 1, 1);
    if (mt) e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
    g->PopAttrib();
    if (mt) geti(e, GL_ACTIVE_TEXTURE_ARB, GL_TEXTURE0_ARB, "GL_ACTIVE_TEXTURE_ARB");
    geti(e, GL_TEXTURE_BINDING_2D, (GLint)t[0], "GL_TEXTURE_BINDING_2D");
    isen(e, GL_TEXTURE_2D, 1, "GL_TEXTURE_2D");
    isen(e, GL_TEXTURE_GEN_S, 0, "GL_TEXTURE_GEN_S");
    v = 0;
    g->GetTexGeniv(GL_S, GL_TEXTURE_GEN_MODE, &v);
    gls_say(e, v == GL_EYE_LINEAR, "GL_TEXTURE_GEN_MODE of s", "%x", v);
    v = 0;
    g->GetTexEnviv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, &v);
    gls_say(e, v == GL_REPLACE, "GL_TEXTURE_ENV_MODE", "%x", v);
    v = 0;
    g->GetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, &v);
    gls_say(e, v == GL_NEAREST, "the bound texture's GL_TEXTURE_MAG_FILTER", "%x", v);
    v = 0;
    g->GetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, &v);
    gls_say(e, v == GL_REPEAT, "the bound texture's GL_TEXTURE_WRAP_S", "%x", v);
    if (mt) {
        e->ext.ActiveTextureARB(GL_TEXTURE1_ARB);
        geti(e, GL_TEXTURE_BINDING_2D, (GLint)t[1], "unit 1's GL_TEXTURE_BINDING_2D");
        v = 0;
        g->GetTexEnviv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, &v);
        gls_say(e, v == GL_DECAL, "unit 1's GL_TEXTURE_ENV_MODE", "%x", v);
        e->ext.ActiveTextureARB(GL_TEXTURE0_ARB);
    }
    /* t[0] nearest, replaced: four blocks of 16 x 16 */
    gls_clear_to(e, 0, 0, 0, 255);
    gls_tquad(e, x0, y0, x1, y1, 0, 0, 1, 1);
    mrect(e, x0, y0, 20, 20, q[0], 1);
    mrect(e, 20, y0, x1, 20, q[1], 1);
    mrect(e, x0, 20, 20, y1, q[2], 1);
    mrect(e, 20, 20, x1, y1, q[3], 1);
    gls_check(e, "the texture, its filter and environment after the pop");
    /* t[1]'s parameter was not bound at the push: it stays */
    g->BindTexture(GL_TEXTURE_2D, t[1]);
    v = 0;
    g->GetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, &v);
    gls_say(e, v == GL_LINEAR, "the other texture's GL_TEXTURE_MAG_FILTER stays", "%x", v);
    g->PushAttrib(GL_ALL_ATTRIB_BITS & ~GL_TEXTURE_BIT);
    g->BindTexture(GL_TEXTURE_2D, t[0]);
    g->PopAttrib();
    geti(e, GL_TEXTURE_BINDING_2D, (GLint)t[0], "GL_TEXTURE_BINDING_2D after a pop of the other groups");
    g->Disable(GL_TEXTURE_2D);
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(2, t);
    balanced(e);
}

/* GL_SCISSOR_BIT: the box and the test */
static void s_scissor(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLint box[4] = { 0, 0, 0, 0 };
    GLubyte b[4];
    g->Enable(GL_SCISSOR_TEST);
    g->Scissor(10, 8, 17, 11);
    g->PushAttrib(GL_SCISSOR_BIT);
    g->Scissor(0, 0, e->w, e->h);
    g->Disable(GL_SCISSOR_TEST);
    g->Rectf(2.0f, 2.0f, 20.0f, 20.0f);
    gls_clear_to(e, 64, 0, 0, 255);
    g->PopAttrib();
    isen(e, GL_SCISSOR_TEST, 1, "GL_SCISSOR_TEST");
    g->GetIntegerv(GL_SCISSOR_BOX, box);
    gls_say(e, box[0] == 10 && box[1] == 8 && box[2] == 17 && box[3] == 11, "GL_SCISSOR_BOX", "%d %d %d %d", box[0],
            box[1], box[2], box[3]);
    ub4(b, 0, 128, 255, 255);
    rect(e, 0, 0, e->w, e->h, b);
    mrect(e, 10, 8, 27, 19, b, 1);
    gls_check(e, "the box 10,8 17x11 after the pop");
    g->PushAttrib(GL_ALL_ATTRIB_BITS & ~GL_SCISSOR_BIT);
    g->Scissor(1, 1, 2, 2);
    g->PopAttrib();
    g->GetIntegerv(GL_SCISSOR_BOX, box);
    gls_say(e, box[0] == 1 && box[1] == 1 && box[2] == 2 && box[3] == 2, "GL_SCISSOR_BOX after a pop of the other groups",
            "%d %d %d %d", box[0], box[1], box[2], box[3]);
    g->Disable(GL_SCISSOR_TEST);
    g->Scissor(0, 0, e->w, e->h);
    balanced(e);
}

/* ------------------------------------------------------------ all, depth, client */

/* GL_ALL_ATTRIB_BITS over a change of many groups at once */
static void s_all(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const double col[4] = { 128 / 255.0, 0, 0, 1 };
    GLint vp[4] = { 0, 0, 0, 0 };
    GLubyte red[4], both[4];
    int x0 = 4, y0 = 4, x1 = e->w - 4, y1 = e->h - 4;
    g->Scissor(x0, y0, x1 - x0, y1 - y0);
    g->Enable(GL_SCISSOR_TEST);
    g->Enable(GL_BLEND);
    g->BlendFunc(GL_ONE, GL_ONE);
    g->ClearColor(0.0f, 0.0f, 128 / 255.0f, 1.0f);
    g->DepthFunc(GL_GREATER);
    g->Color4ub(128, 0, 0, 255);
    g->PushAttrib(GL_ALL_ATTRIB_BITS);
    g->Disable(GL_SCISSOR_TEST);
    g->Disable(GL_BLEND);
    g->BlendFunc(GL_ZERO, GL_ZERO);
    g->ClearColor(1.0f, 0.0f, 0.0f, 1.0f);
    g->DepthFunc(GL_LESS);
    g->Color4ub(0, 255, 0, 255);
    g->Viewport(0, 0, e->w / 2, e->h / 2);
    g->MatrixMode(GL_PROJECTION);
    g->ShadeModel(GL_FLAT);
    g->Rectf(2.0f, 2.0f, 20.0f, 20.0f);
    g->Clear(GL_COLOR_BUFFER_BIT);      /* red everywhere */
    g->PopAttrib();
    geti(e, GL_MATRIX_MODE, GL_MODELVIEW, "GL_MATRIX_MODE");
    geti(e, GL_DEPTH_FUNC, GL_GREATER, "GL_DEPTH_FUNC");
    geti(e, GL_SHADE_MODEL, GL_SMOOTH, "GL_SHADE_MODEL");
    getf(e, GL_CURRENT_COLOR, 4, col, "GL_CURRENT_COLOR");
    g->GetIntegerv(GL_VIEWPORT, vp);
    gls_say(e, vp[0] == 0 && vp[1] == 0 && vp[2] == e->w && vp[3] == e->h, "GL_VIEWPORT", "%d %d %d %d", vp[0], vp[1],
            vp[2], vp[3]);
    /* the scissored clear to blue, the current red added in the box; red outside */
    g->Clear(GL_COLOR_BUFFER_BIT);
    g->Rectf(0.0f, 0.0f, (GLfloat)e->w, (GLfloat)e->h);
    ub4(red, 255, 0, 0, 255);
    ub4(both, 128, 0, 128, 255);
    mrect(e, 0, 0, e->w, e->h, red, 1);
    mrect(e, x0, y0, x1, y1, both, 1);
    gls_check(e, "every group at once");
    g->Disable(GL_SCISSOR_TEST);
    g->Disable(GL_BLEND);
    g->BlendFunc(GL_ONE, GL_ZERO);
    g->ClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    g->DepthFunc(GL_LESS);
    g->Scissor(0, 0, e->w, e->h);
    balanced(e);
}

/* GL_MAX_ATTRIB_STACK_DEPTH (caps.c's row: attrib/depth), the stack
 * filled to it, overflow and underflow (6.1.14) */
static void s_depth(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLint max = -1, v = -1, i, wrong = 0;
    g->GetIntegerv(GL_MAX_ATTRIB_STACK_DEPTH, &max);
    gls_say(e, err(e) == GL_NO_ERROR && max >= 16, "GL_MAX_ATTRIB_STACK_DEPTH", "%d (GL 1.1: at least 16)", max);
    if (max < 16 || max > 1024) return;
    for (i = 0; i < max; i++) {
        g->ClearStencil(i + 1);
        g->PushAttrib(GL_STENCIL_BUFFER_BIT);
    }
    gls_expect_error(e, GL_NO_ERROR, "pushes up to the maximum");
    geti(e, GL_ATTRIB_STACK_DEPTH, max, "GL_ATTRIB_STACK_DEPTH at the maximum");
    g->ClearStencil(9999);
    g->PushAttrib(GL_STENCIL_BUFFER_BIT);
    gls_expect_error(e, GL_STACK_OVERFLOW, "a push beyond the maximum");
    geti(e, GL_ATTRIB_STACK_DEPTH, max, "GL_ATTRIB_STACK_DEPTH after the overflow");
    geti(e, GL_STENCIL_CLEAR_VALUE, 9999, "the state after the overflow");
    for (i = max; i > 0; i--) {
        g->PopAttrib();
        g->GetIntegerv(GL_STENCIL_CLEAR_VALUE, &v);
        if (v != i) wrong++;
    }
    gls_say(e, !wrong, "each pop gives its level's state back", "%d wrong", wrong);
    gls_expect_error(e, GL_NO_ERROR, "pops down to the bottom");
    geti(e, GL_ATTRIB_STACK_DEPTH, 0, "GL_ATTRIB_STACK_DEPTH at the bottom");
    g->PopAttrib();
    gls_expect_error(e, GL_STACK_UNDERFLOW, "a pop of the empty stack");
    geti(e, GL_STENCIL_CLEAR_VALUE, 1, "the state after the underflow");
    g->ClearStencil(0);
}

/* glPushClientAttrib: GL_MAX_CLIENT_ATTRIB_STACK_DEPTH (caps.c's row:
 * attrib/client), overflow, underflow; the pixel stores and the vertex
 * arrays back, an array draw after the pop */
static void s_client(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLfloat va[8] = { 4, 4, 30, 4, 30, 30, 4, 30 };
    static const GLshort vb[12] = { 0, 0, 0, 10, 0, 0, 10, 10, 0, 0, 10, 0 };
    static const GLubyte ca[16] = { 255, 128, 0, 255, 255, 128, 0, 255, 255, 128, 0, 255, 255, 128, 0, 255 };
    GLint max = -1, i;
    GLvoid *p = NULL;
    GLubyte b[4];
    g->GetIntegerv(GL_MAX_CLIENT_ATTRIB_STACK_DEPTH, &max);
    gls_say(e, err(e) == GL_NO_ERROR && max >= 16, "GL_MAX_CLIENT_ATTRIB_STACK_DEPTH", "%d (GL 1.1: at least 16)", max);
    if (max >= 16 && max <= 1024) {
        for (i = 0; i < max; i++) g->PushClientAttrib(GL_CLIENT_ALL_ATTRIB_BITS);
        gls_expect_error(e, GL_NO_ERROR, "pushes up to the maximum");
        geti(e, GL_CLIENT_ATTRIB_STACK_DEPTH, max, "GL_CLIENT_ATTRIB_STACK_DEPTH at the maximum");
        g->PushClientAttrib(GL_CLIENT_ALL_ATTRIB_BITS);
        gls_expect_error(e, GL_STACK_OVERFLOW, "a push beyond the maximum");
        for (i = 0; i < max; i++) g->PopClientAttrib();
        gls_expect_error(e, GL_NO_ERROR, "pops down to the bottom");
        g->PopClientAttrib();
        gls_expect_error(e, GL_STACK_UNDERFLOW, "a pop of the empty stack");
    }
    geti(e, GL_CLIENT_ATTRIB_STACK_DEPTH, 0, "GL_CLIENT_ATTRIB_STACK_DEPTH");
    /* the state: alignments, the vertex and colour arrays, the client unit */
    g->PixelStorei(GL_PACK_ALIGNMENT, 2);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    g->VertexPointer(2, GL_FLOAT, 0, va);
    g->ColorPointer(4, GL_UNSIGNED_BYTE, 0, ca);
    g->EnableClientState(GL_VERTEX_ARRAY);
    g->EnableClientState(GL_COLOR_ARRAY);
    g->PushClientAttrib(GL_CLIENT_ALL_ATTRIB_BITS);
    g->PixelStorei(GL_PACK_ALIGNMENT, 8);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 8);
    g->VertexPointer(3, GL_SHORT, 0, vb);
    g->DisableClientState(GL_COLOR_ARRAY);
    if (e->ext.ClientActiveTextureARB) e->ext.ClientActiveTextureARB(GL_TEXTURE1_ARB);
    g->DrawArrays(GL_QUADS, 0, 4);
    g->PopClientAttrib();
    geti(e, GL_PACK_ALIGNMENT, 2, "GL_PACK_ALIGNMENT");
    geti(e, GL_UNPACK_ALIGNMENT, 1, "GL_UNPACK_ALIGNMENT");
    geti(e, GL_VERTEX_ARRAY_SIZE, 2, "GL_VERTEX_ARRAY_SIZE");
    geti(e, GL_VERTEX_ARRAY_TYPE, GL_FLOAT, "GL_VERTEX_ARRAY_TYPE");
    g->GetPointerv(GL_VERTEX_ARRAY_POINTER, &p);
    gls_say(e, p == (const GLvoid *)va, "GL_VERTEX_ARRAY_POINTER", "%s", p == (const GLvoid *)va ? "the first" : "another");
    isen(e, GL_COLOR_ARRAY, 1, "GL_COLOR_ARRAY");
    if (e->ext.ClientActiveTextureARB) geti(e, GL_CLIENT_ACTIVE_TEXTURE_ARB, GL_TEXTURE0_ARB, "GL_CLIENT_ACTIVE_TEXTURE_ARB");
    gls_clear_to(e, 0, 0, 0, 255);
    g->Color4ub(0, 0, 255, 255);        /* the colour array, not this */
    g->DrawArrays(GL_QUADS, 0, 4);
    ub4(b, 255, 128, 0, 255);
    mrect(e, 4, 4, 30, 30, b, 1);
    gls_check(e, "glDrawArrays from the arrays back after the pop");
    /* one bit: the other's state stays */
    g->PushClientAttrib(GL_CLIENT_PIXEL_STORE_BIT);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    g->DisableClientState(GL_COLOR_ARRAY);
    g->PopClientAttrib();
    geti(e, GL_UNPACK_ALIGNMENT, 1, "GL_UNPACK_ALIGNMENT after a pop of GL_CLIENT_PIXEL_STORE_BIT");
    isen(e, GL_COLOR_ARRAY, 0, "GL_COLOR_ARRAY after a pop of GL_CLIENT_PIXEL_STORE_BIT");
    g->DisableClientState(GL_VERTEX_ARRAY);
    g->PixelStorei(GL_PACK_ALIGNMENT, 4);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    geti(e, GL_CLIENT_ATTRIB_STACK_DEPTH, 0, "GL_CLIENT_ATTRIB_STACK_DEPTH at the end");
}

const struct gls_scene gls_scenes_attrib[] = {
    { "attrib", "current", s_current },
    { "attrib", "point", s_point },
    { "attrib", "line", s_line },
    { "attrib", "polygon", s_polygon },
    { "attrib", "polygon-stipple", s_polygon_stipple },
    { "attrib", "pixel-mode", s_pixel_mode },
    { "attrib", "lighting", s_lighting },
    { "attrib", "fog", s_fog },
    { "attrib", "depth-buffer", s_depth_buffer },
    { "attrib", "accum-buffer", s_accum_buffer },
    { "attrib", "stencil-buffer", s_stencil_buffer },
    { "attrib", "viewport", s_viewport },
    { "attrib", "transform", s_transform },
    { "attrib", "enable", s_enable },
    { "attrib", "color-buffer", s_color_buffer },
    { "attrib", "hint", s_hint },
    { "attrib", "eval", s_eval },
    { "attrib", "list", s_list },
    { "attrib", "texture", s_texture },
    { "attrib", "scissor", s_scissor },
    { "attrib", "all", s_all },
    { "attrib", "depth", s_depth },
    { "attrib", "client", s_client },
    { NULL, NULL, NULL },
};

/* before every scene: no entry left on either stack (only a scene that
 * failed leaves one, and a leftover's pop runs after scenes.c's reset:
 * the next scene may then start from other state, after a failure that
 * already showed), and the state these scenes change that scenes.c's
 * reset does not set: the hints, the point size, the line width, the
 * smoothing enables and the fog index */
void gls_reset_attrib(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLenum t[5] = { GL_PERSPECTIVE_CORRECTION_HINT, GL_POINT_SMOOTH_HINT, GL_LINE_SMOOTH_HINT,
                                 GL_POLYGON_SMOOTH_HINT, GL_FOG_HINT };
    GLint n = 0;
    int k;
    g->GetIntegerv(GL_ATTRIB_STACK_DEPTH, &n);
    while (n-- > 0) g->PopAttrib();
    n = 0;
    g->GetIntegerv(GL_CLIENT_ATTRIB_STACK_DEPTH, &n);
    while (n-- > 0) g->PopClientAttrib();
    for (k = 0; k < 5; k++) g->Hint(t[k], GL_DONT_CARE);
    g->PointSize(1.0f);
    g->LineWidth(1.0f);
    g->Disable(GL_POINT_SMOOTH);
    g->Disable(GL_LINE_SMOOTH);
    g->Fogf(GL_FOG_INDEX, 0.0f);
}
