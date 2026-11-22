/* SPDX-License-Identifier: MIT */
/*
 * scenes_raster.c - the scenes of rasterisation (docs/history/plans/gl11-plan.md
 * 5, WP5): `stipple` (the polygon stipple and its anchoring, the line
 * stipple along segments, strips and loops, its repeat factor and its
 * counter in polygon mode GL_LINE), `logicop` (the sixteen operations at
 * the drawable's depth, with dithering), `edgeflag` (separate triangles,
 * quadrilaterals and polygons in GL_LINE and GL_POINT, from arrays),
 * `wide` (wide lines and points, smooth lines and points judged by their
 * coverage), `stencil/clear-mask`. Written against the GL API and judged
 * against scenes.c's model (scenes_int.h); GL 1.1 section numbers as
 * there. Under forced FSAA (gls_ms_n() > 1) lines are GL 1.3's
 * multisample rectangles and points its squares (docs/hw/3d.md "In
 * OpenGL"), and the driver sends no point and line smoothing (Mesa's
 * state tracker on a multisampled framebuffer).
 */
#include "scenes_int.h"

#define EDGE 0.05                       /* as scenes.c: closer to an edge is not judged */

static const double black[4] = { 0, 0, 0, 1 };

/* ------------------------------------------------------------ maths without libm */

static double flo(double v)
{
    double t = (double)(long)v;
    return t > v ? t - 1.0 : t;
}

static double absd(double v) { return v < 0 ? -v : v; }

static double sqr_root(double v)
{
    double s = v > 1 ? v : 1;
    int n;
    if (v <= 0) return 0;
    for (n = 0; n < 60; n++) s = 0.5 * (s + v / s);
    return s;
}

/* 3.3, 3.4.2: a width or size rounded to the nearest integer, at least 1 */
static int round_w(double w)
{
    int r = (int)(w + 0.5);
    return r < 1 ? 1 : r;
}

static void cls(struct gls *e)
{
    gls_clear_to(e, 0, 0, 0, 255);
}

/* ------------------------------------------------------------ lines in the model */

/* One segment of width w (the line stipple off: pat 0xffff) as GL draws
 * it. One sample a pixel (3.4.1, 3.4.2): the fragments of the
 * diamond-exit rule (the first pixel drawn, the last not; end points
 * inside their pixels' diamonds, the minor coordinate of a wide segment
 * offset by (w - 1) / 2 first), in order, a column (row) of round(w)
 * fragments at each step; the stipple counter *s counts the steps, and a
 * step whose bit (*s / r) mod 16 is 0 leaves its fragments out. Forced
 * FSAA (3.4.4 of GL 1.3): the samples inside the rectangle of width w
 * along the segment, its ends square at the end points, cut into unit
 * lengths counted on from *s as the stipple's "fragments"; *s advances by
 * the segment's length in whole units. A pixel the model cannot place
 * within EDGE is not judged. */
static void m_wline(struct gls *e, double x0, double y0, double x1, double y1, double w, const double *c, unsigned pat,
                    int r, int *s)
{
    double dx = x1 - x0, dy = y1 - y0;
    int xmajor = absd(dx) >= absd(dy), wi = round_w(w);
    int ms = gls_ms_n();
    if (r < 1) r = 1;
    if (w < 1.0) w = 1.0;               /* the driver clamps to the range, 1..10 (3.4.2) */
    if (ms > 1) {
        double len = sqr_root(dx * dx + dy * dy), ux, uy, base = *s;
        int x, y, k;
        if (len == 0.0) return;
        ux = dx / len;
        uy = dy / len;
        for (y = 0; y < e->h; y++)
            for (x = 0; x < e->w; x++) {
                double ds[16];
                int any = 0;
                for (k = 0; k < ms; k++) {
                    double qx = x + gls_ms_off[k][0] - x0, qy = y + gls_ms_off[k][1] - y0;
                    double along = qx * ux + qy * uy, across = absd(qx * -uy + qy * ux), v = along;
                    if (len - along < v) v = len - along;
                    if (w * 0.5 - across < v) v = w * 0.5 - across;
                    /* a width between whole pixels: forced 2x rasterizes it
                     * in coarser steps (2.6 and 2.4 as about 2.5): the
                     * samples within 0.25 of a long edge not judged */
                    if (w != (double)(int)w && absd(w * 0.5 - across) < 0.25) v = 0.0;
                    if (v > -EDGE && pat != 0xffffu) {
                        double u = (base + along) / r, f = u - flo(u), db = f < 1 - f ? f : 1 - f;
                        int bit = (int)((pat >> ((unsigned)flo(u) & 15u)) & 1u);
                        db *= r;
                        if (!bit) v = v > 0 ? -db : v;
                        else if (db < v) v = db;
                    }
                    ds[k] = v;
                    if (v > -1.5) any = 1;
                }
                if (any) gls_m_cover(e, x, y, ds, c, 1);
            }
        *s += (int)(len + 0.5);
        return;
    }
    {
        double off = (wi - 1) * 0.5;
        double ax = xmajor ? x0 : x0 - off, ay = xmajor ? y0 - off : y0;
        double bx = xmajor ? x1 : x1 - off, by = xmajor ? y1 - off : y1;
        int i0 = (int)flo(xmajor ? ax : ay), i1 = (int)flo(xmajor ? bx : by), step = i1 >= i0 ? 1 : -1, i, k;
        double ddx = bx - ax, ddy = by - ay;
        for (i = i0; i != i1; i += step, (*s)++) {
            int on = (int)((pat >> ((unsigned)(*s / r) & 15u)) & 1u), j;
            double o, f;
            if (i == i0) o = xmajor ? ay : ax;  /* the start pixel: the one whose diamond holds the end point */
            else o = xmajor ? ay + (i + 0.5 - ax) / ddx * ddy : ax + (i + 0.5 - ay) / ddy * ddx;
            j = (int)flo(o);
            f = o - j;
            if (f < EDGE || f > 1 - EDGE) {
                for (k = -1; k <= wi; k++) {
                    if (xmajor) gls_m_dc(e, i, j + k - 1 + (f > 0.5));
                    else gls_m_dc(e, j + k - 1 + (f > 0.5), i);
                }
                continue;
            }
            for (k = 0; k < wi; k++) {
                if (!on) continue;      /* the background stays (judged) */
                if (xmajor) gls_m_set(e, i, j + k, c, 1);
                else gls_m_set(e, j + k, i, c, 1);
            }
        }
    }
}

/* a segment of width 1 without stipple */
static void m_seg(struct gls *e, double x0, double y0, double x1, double y1, const double *c)
{
    int s = 0;
    m_wline(e, x0, y0, x1, y1, 1.0, c, 0xffffu, 1, &s);
}

/* the pixels within `rad` of (x, y) not judged (where edges meet) */
static void m_dc_around(struct gls *e, double x, double y, double rad)
{
    int i, j;
    for (j = (int)flo(y - rad); j <= (int)flo(y + rad); j++)
        for (i = (int)flo(x - rad); i <= (int)flo(x + rad); i++) gls_m_dc(e, i, j);
}

/* ------------------------------------------------------------ stipple: polygons */

/* the scenes' polygon stipple: bit (x, y) of GL's 32 x 32 pattern, x
 * from the left, y from the bottom row; neither symmetric nor periodic
 * below 32 in either direction */
static int pbit(int x, int y)
{
    x &= 31;
    y &= 31;
    return (x * 5 + y * 3 + ((x * y) >> 2) + (y >> 3)) % 7 < 3;
}

/* the pattern as glPolygonStipple takes it: rows from the bottom, 4 bytes
 * a row, the leftmost pixel in the most significant bit (3.6.4); lsb:
 * GL_UNPACK_LSB_FIRST's order */
static void stipple_bytes(GLubyte *m, int lsb)
{
    int x, y;
    for (x = 0; x < 128; x++) m[x] = 0;
    for (y = 0; y < 32; y++)
        for (x = 0; x < 32; x++)
            if (pbit(x, y)) m[y * 4 + x / 8] |= (GLubyte)(lsb ? 1u << (x & 7) : 0x80u >> (x & 7));
}

/* the pixels the stipple leaves out keep the background, in all their
 * samples (3.5.2: a fragment is discarded by its window position) */
static void m_stipple_out(struct gls *e, const double *bg)
{
    int x, y;
    for (y = 0; y < e->h; y++)
        for (x = 0; x < e->w; x++)
            if (!pbit(x, y)) gls_m_set(e, x, y, bg, 1);
}

static void s_polygon(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLubyte m[128], back[128];
    struct mv a, b, cc;
    double c[4];
    GLubyte cb[4];
    int i, same = 1, x, y, lit = 0, lost = 0;
    stipple_bytes(m, 0);
    g->PolygonStipple(m);
    for (i = 0; i < 128; i++) back[i] = 0;
    g->GetPolygonStipple(back);
    for (i = 0; i < 128; i++)
        if (back[i] != m[i]) same = 0;
    gls_say(e, same, "glGetPolygonStipple", "the pattern as given");
    g->Enable(GL_POLYGON_STIPPLE);
    cls(e);
    gls_colour_of(1, c, cb);
    gls_col(e, cb);
    g->Rectf(0.0f, 0.0f, (GLfloat)e->w, (GLfloat)e->h);
    gls_m_rect(e, 0, 0, e->w, e->h, c);
    m_stipple_out(e, black);
    gls_check(e, "a rectangle over the drawable");
    cls(e);
    gls_colour_of(2, c, cb);
    gls_col(e, cb);
    a = gls_wv(3.3, 2.7, c);
    b = gls_wv(60.2, 9.1, c);
    cc = gls_wv(20.7, 45.3, c);
    g->Begin(GL_TRIANGLES);
    gls_vtx(e, a.x, a.y);
    gls_vtx(e, b.x, b.y);
    gls_vtx(e, cc.x, cc.y);
    g->End();
    gls_m_tri(e, &a, &b, &cc, c);
    m_stipple_out(e, black);
    gls_check(e, "a triangle, its edges stippled too");
    /* disabled: every fragment */
    g->Disable(GL_POLYGON_STIPPLE);
    cls(e);
    gls_col(e, cb);
    g->Rectf(4.0f, 4.0f, 40.0f, 30.0f);
    gls_m_rect(e, 4, 4, 40, 30, c);
    gls_check(e, "disabled: not stippled");
    /* 3.5.4: the stipple applies to filled polygons only; an outline in
     * GL_LINE loses none of its pixels to it (counted as raster/polymode
     * does: the hardware's outline is judged there) */
    g->Enable(GL_POLYGON_STIPPLE);
    cls(e);
    g->PolygonMode(GL_FRONT_AND_BACK, GL_LINE);
    gls_col(e, cb);
    g->Rectf(4.5f, 4.5f, 30.5f, 20.5f);
    g->PolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    gls_read_all(e);
    for (x = 6; x <= 28; x++)
        for (y = 4; y <= 20; y += 16) {
            const GLubyte *px = &gls_got[(y * e->w + x) * 4];
            lit += px[0] || px[1] || px[2];
        }
    for (x = 6; x <= 28; x++) {
        lost += !pbit(x, 4) + !pbit(x, 20);
    }
    gls_say(e, lit == 2 * 23, "GL_LINE outline: not stippled", "%d of %d pixels of the long edges drawn (%d would be stippled)",
            lit, 2 * 23, lost);
    g->Disable(GL_POLYGON_STIPPLE);
}

/* the pattern belongs to the window, not to the primitive or the
 * viewport (3.5.2: x_w mod 32, y_w mod 32), from its lowest row on any
 * drawable height; the unpack store reaches it (3.6.4) */
static void s_polygon_anchor(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLubyte m[128];
    double c[4];
    GLubyte cb[4];
    GLint lsb = 0;
    stipple_bytes(m, 0);
    g->PolygonStipple(m);
    g->Enable(GL_POLYGON_STIPPLE);
    cls(e);
    g->Viewport(5, 3, e->w - 5, e->h - 3);
    g->MatrixMode(GL_PROJECTION);
    g->LoadIdentity();
    g->Ortho(5.0, e->w, 3.0, e->h, -1.0, 1.0);  /* object coordinates stay window coordinates */
    g->MatrixMode(GL_MODELVIEW);
    g->Translatef(3.0f, 2.0f, 0.0f);
    gls_colour_of(3, c, cb);
    gls_col(e, cb);
    g->Rectf(7.0f, 6.0f, 37.0f, 28.0f);
    gls_m_rect(e, 10, 8, 40, 30, c);
    gls_colour_of(4, c, cb);
    gls_col(e, cb);
    g->Rectf(30.0f, 18.0f, 57.0f, 42.0f);
    gls_m_rect(e, 33, 20, 60, 44, c);
    g->LoadIdentity();
    g->Viewport(0, 0, e->w, e->h);
    g->MatrixMode(GL_PROJECTION);
    g->LoadIdentity();
    g->Ortho(0.0, e->w, 0.0, e->h, -1.0, 1.0);
    g->MatrixMode(GL_MODELVIEW);
    m_stipple_out(e, black);
    gls_check(e, "two rectangles under a moved viewport and modelview");
    /* the same pattern given least significant bit first */
    g->PixelStorei(GL_UNPACK_LSB_FIRST, GL_TRUE);
    g->GetIntegerv(GL_UNPACK_LSB_FIRST, &lsb);
    while (g->GetError() != GL_NO_ERROR) { }
    if (lsb) {
        stipple_bytes(m, 1);
        g->PolygonStipple(m);
        g->PixelStorei(GL_UNPACK_LSB_FIRST, GL_FALSE);
        cls(e);
        gls_col(e, cb);
        g->Rectf(0.0f, 0.0f, (GLfloat)e->w, (GLfloat)e->h);
        gls_m_rect(e, 0, 0, e->w, e->h, c);
        m_stipple_out(e, black);
        gls_check(e, "the pattern unpacked least significant bit first");
    } else {
        gls_note(e, "GL_UNPACK_LSB_FIRST not taken: that check waits for glPixelStore (WP3)");
    }
    g->Disable(GL_POLYGON_STIPPLE);
}

/* ------------------------------------------------------------ stipple: lines */

static void s_line(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const unsigned pat = 0x33cfu;
    double c[4];
    GLubyte cb[4];
    int s;
    g->LineStipple(1, (GLushort)pat);
    g->Enable(GL_LINE_STIPPLE);
    cls(e);
    gls_colour_of(1, c, cb);
    gls_col(e, cb);
    g->Begin(GL_LINES);                 /* 3.4.2: the counter starts at 0 for each segment */
    gls_vtx(e, 4.5, 10.5); gls_vtx(e, 44.5, 10.5);
    gls_vtx(e, 50.5, 4.5); gls_vtx(e, 50.5, 40.5);
    gls_vtx(e, 4.5, 20.3); gls_vtx(e, 40.5, 30.1);
    gls_vtx(e, 44.5, 44.5); gls_vtx(e, 8.5, 38.5);    /* right to left */
    g->End();
    s = 0; m_wline(e, 4.5, 10.5, 44.5, 10.5, 1, c, pat, 1, &s);
    s = 0; m_wline(e, 50.5, 4.5, 50.5, 40.5, 1, c, pat, 1, &s);
    s = 0; m_wline(e, 4.5, 20.3, 40.5, 30.1, 1, c, pat, 1, &s);
    s = 0; m_wline(e, 44.5, 44.5, 8.5, 38.5, 1, c, pat, 1, &s);
    gls_check(e, "GL_LINES: pattern 0x33cf from each segment's start");
    /* glBegin starts the counter again */
    cls(e);
    g->Begin(GL_LINE_STRIP);
    gls_vtx(e, 4.5, 10.5); gls_vtx(e, 34.5, 10.5);
    g->End();
    g->Begin(GL_LINE_STRIP);
    gls_vtx(e, 4.5, 20.5); gls_vtx(e, 34.5, 20.5);
    g->End();
    s = 0; m_wline(e, 4.5, 10.5, 34.5, 10.5, 1, c, pat, 1, &s);
    s = 0; m_wline(e, 4.5, 20.5, 34.5, 20.5, 1, c, pat, 1, &s);
    gls_check(e, "each glBegin from 0");
    g->Disable(GL_LINE_STIPPLE);
}

/* strips and loops: the counter runs on from segment to segment (3.4.2) */
static void s_line_strip(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const unsigned pat = 0x0f3du;
    double c[4];
    GLubyte cb[4];
    int s;
    g->LineStipple(1, (GLushort)pat);
    g->Enable(GL_LINE_STIPPLE);
    cls(e);
    gls_colour_of(2, c, cb);
    gls_col(e, cb);
    g->Begin(GL_LINE_STRIP);            /* an L: 24 down, 26 right */
    gls_vtx(e, 4.5, 30.5); gls_vtx(e, 4.5, 6.5); gls_vtx(e, 30.5, 6.5);
    g->End();
    s = 0;
    m_wline(e, 4.5, 30.5, 4.5, 6.5, 1, c, pat, 1, &s);
    m_wline(e, 4.5, 6.5, 30.5, 6.5, 1, c, pat, 1, &s);
    gls_colour_of(3, c, cb);
    gls_col(e, cb);
    g->Begin(GL_LINE_LOOP);             /* a rectangle 20 by 14, closed */
    gls_vtx(e, 36.5, 4.5); gls_vtx(e, 56.5, 4.5); gls_vtx(e, 56.5, 18.5); gls_vtx(e, 36.5, 18.5);
    g->End();
    s = 0;
    m_wline(e, 36.5, 4.5, 56.5, 4.5, 1, c, pat, 1, &s);
    m_wline(e, 56.5, 4.5, 56.5, 18.5, 1, c, pat, 1, &s);
    m_wline(e, 56.5, 18.5, 36.5, 18.5, 1, c, pat, 1, &s);
    m_wline(e, 36.5, 18.5, 36.5, 4.5, 1, c, pat, 1, &s);
    gls_check(e, "GL_LINE_STRIP and GL_LINE_LOOP: the counter runs on");
    g->Disable(GL_LINE_STIPPLE);
}

/* the repeat factor: each bit for r steps; r = 256 the largest (the
 * hardware's 8 bits of factor - 1) */
static void s_line_factor(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    double c[4];
    GLubyte cb[4];
    GLint v[2] = { 0, 0 };
    int s;
    g->Enable(GL_LINE_STIPPLE);
    cls(e);
    gls_colour_of(4, c, cb);
    gls_col(e, cb);
    g->LineStipple(3, 0x0f3d);
    g->Begin(GL_LINES);
    gls_vtx(e, 2.5, 6.5); gls_vtx(e, 62.5, 6.5);
    g->End();
    s = 0; m_wline(e, 2.5, 6.5, 62.5, 6.5, 1, c, 0x0f3du, 3, &s);
    g->LineStipple(7, 0x0005);
    g->Begin(GL_LINES);
    gls_vtx(e, 2.5, 14.5); gls_vtx(e, 62.5, 14.5);
    g->End();
    s = 0; m_wline(e, 2.5, 14.5, 62.5, 14.5, 1, c, 0x0005u, 7, &s);
    g->LineStipple(256, 0xfffe);        /* bit 0 for 256 steps: nothing of 60 */
    g->Begin(GL_LINES);
    gls_vtx(e, 2.5, 22.5); gls_vtx(e, 62.5, 22.5);
    g->End();
    g->LineStipple(256, 0x0001);        /* ... and everything */
    g->Begin(GL_LINES);
    gls_vtx(e, 2.5, 30.5); gls_vtx(e, 62.5, 30.5);
    g->End();
    s = 0; m_wline(e, 2.5, 30.5, 62.5, 30.5, 1, c, 0xffffu, 1, &s);
    g->LineStipple(0, 0x5555);          /* a factor below 1 is 1 */
    g->Begin(GL_LINES);
    gls_vtx(e, 2.5, 38.5); gls_vtx(e, 62.5, 38.5);
    g->End();
    s = 0; m_wline(e, 2.5, 38.5, 62.5, 38.5, 1, c, 0x5555u, 1, &s);
    gls_check(e, "factors 3, 7, 256 and 0 (taken as 1)");
    g->GetIntegerv(GL_LINE_STIPPLE_PATTERN, v);
    g->GetIntegerv(GL_LINE_STIPPLE_REPEAT, v + 1);
    gls_say(e, v[0] == 0x5555 && v[1] == 1, "glGet", "pattern %x repeat %d", (unsigned)v[0], v[1]);
    g->Disable(GL_LINE_STIPPLE);
}

/* polygon mode GL_LINE: the outline is stippled as line segments
 * (3.5.4); the counter starts at each polygon and runs on around its
 * edges in their order, as Mesa draws it (tnl t_vb_rendertmp.h
 * RESET_STIPPLE before each unfilled primitive) */
static const double pm_v[8][2] = { { 4.5, 4.5 }, { 28.5, 4.5 }, { 28.5, 22.5 }, { 4.5, 22.5 },
                                   { 34.5, 8.5 }, { 58.5, 8.5 }, { 58.5, 40.5 }, { 34.5, 40.5 } };

/* the two outlines with the counter from 0 at each polygon (how 0), at
 * each edge (1), or running on over the whole primitive (2) */
static void m_pm(struct gls *e, const double *c, unsigned pat, int how)
{
    int q, i, s = 0;
    gls_m_fill(e, black);
    for (q = 0; q < 2; q++) {
        if (how == 0) s = 0;
        for (i = 0; i < 4; i++) {
            const double *a = pm_v[4 * q + i], *b = pm_v[4 * q + (i + 1) % 4];
            if (how == 1) s = 0;
            m_wline(e, a[0], a[1], b[0], b[1], 1, c, pat, 1, &s);
        }
    }
    for (i = 0; i < 8; i++) m_dc_around(e, pm_v[i][0], pm_v[i][1], 1.0);
}

static int wrong_now(const struct gls *e)
{
    int i, n = 0;
    for (i = 0; i < e->w * e->h; i++)
        if (gls_care[i] && !gls_pixel_ok(e, i)) n++;
    return n;
}

static void s_line_polymode(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const unsigned pat = 0x0f3du;
    static const char *const how[3] = { "each polygon", "each edge", "the primitive" };
    double c[4];
    GLubyte cb[4];
    int i, k, w[3];
    g->LineStipple(1, (GLushort)pat);
    g->Enable(GL_LINE_STIPPLE);
    g->PolygonMode(GL_FRONT_AND_BACK, GL_LINE);
    cls(e);
    gls_colour_of(5, c, cb);
    gls_col(e, cb);
    g->Begin(GL_QUADS);
    for (i = 0; i < 8; i++) gls_vtx(e, pm_v[i][0], pm_v[i][1]);
    g->End();
    g->PolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    g->Disable(GL_LINE_STIPPLE);
    gls_read_all(e);
    for (k = 0; k < 3; k++) {
        m_pm(e, c, pat, k);
        w[k] = wrong_now(e);
    }
    gls_note(e, "pixels off the model with the counter from 0 at %s: %d, at %s: %d, over %s: %d", how[0], w[0], how[1],
             w[1], how[2], w[2]);
    m_pm(e, c, pat, 0);
    gls_check(e, "two outlines, the counter from 0 at each polygon");
}

/* ------------------------------------------------------------ logic operations (4.1.9) */

/* operation op (GL_CLEAR + k) on source s and destination d, bits wide */
static unsigned lop(GLenum op, unsigned s, unsigned d, int bits)
{
    unsigned r, m = (1u << bits) - 1u;
    switch (op) {
    case GL_CLEAR: r = 0; break;
    case GL_AND: r = s & d; break;
    case GL_AND_REVERSE: r = s & ~d; break;
    case GL_COPY: r = s; break;
    case GL_AND_INVERTED: r = ~s & d; break;
    case GL_NOOP: r = d; break;
    case GL_XOR: r = s ^ d; break;
    case GL_OR: r = s | d; break;
    case GL_NOR: r = ~(s | d); break;
    case GL_EQUIV: r = ~(s ^ d); break;
    case GL_INVERT: r = ~d; break;
    case GL_OR_REVERSE: r = s | ~d; break;
    case GL_COPY_INVERTED: r = ~s; break;
    case GL_OR_INVERTED: r = ~s | d; break;
    case GL_NAND: r = ~(s & d); break;
    default: r = ~0u; break;            /* GL_SET */
    }
    return r & m;
}

/* the bits a byte colour is stored in (the ROP's rule, docs/hw/3d.md: the
 * byte's top bits) */
static unsigned stored(int byte, int bits)
{
    return bits >= 8 ? (unsigned)byte : (unsigned)byte >> (8 - bits);
}

/* sixteen cells of 16 x 12, one operation each, over two destination
 * colours; blending is on and must not apply */
static void s_ops(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLubyte sc[4] = { 0xc8, 0x5a, 0x33, 0xf0 };
    static const GLubyte dc[2][4] = { { 0x96, 0xf0, 0x0f, 0x3c }, { 0x2d, 0x87, 0xe1, 0xa5 } };
    GLint mode = 0;
    int k, h, ch;
    cls(e);
    for (k = 0; k < 16; k++) {
        int x0 = (k % 4) * 16, y0 = (k / 4) * 12;
        for (h = 0; h < 2; h++) {
            g->Color4ub(dc[h][0], dc[h][1], dc[h][2], dc[h][3]);
            g->Rectf((GLfloat)(x0 + 8 * h), (GLfloat)y0, (GLfloat)(x0 + 8 * h + 8), (GLfloat)(y0 + 12));
        }
    }
    g->Enable(GL_BLEND);
    g->BlendFunc(GL_ONE, GL_ONE);
    g->Enable(GL_COLOR_LOGIC_OP);
    g->Color4ub(sc[0], sc[1], sc[2], sc[3]);
    for (k = 0; k < 16; k++) {
        int x0 = (k % 4) * 16, y0 = (k / 4) * 12;
        GLenum op = GL_CLEAR + (GLenum)k;
        g->LogicOp(op);
        g->Rectf((GLfloat)x0 + 1.0f, (GLfloat)y0 + 1.0f, (GLfloat)(x0 + 15), (GLfloat)(y0 + 11));
        for (h = 0; h < 2; h++) {
            int xs = x0 + 8 * h;
            double cd[4], co[4];
            for (ch = 0; ch < 4; ch++) {
                int b = gls_bits_of(e, ch);
                cd[ch] = dc[h][ch] / 255.0;
                co[ch] = b ? gls_expand((int)lop(op, stored(sc[ch], b), stored(dc[h][ch], b), b), b) / 255.0 : 1.0;
            }
            gls_m_rect(e, xs, y0, xs + 8, y0 + 12, cd);
            gls_m_rect(e, h ? xs : xs + 1, y0 + 1, h ? xs + 7 : xs + 8, y0 + 11, co);
        }
    }
    g->GetIntegerv(GL_LOGIC_OP_MODE, &mode);
    g->Disable(GL_COLOR_LOGIC_OP);
    g->Disable(GL_BLEND);
    g->BlendFunc(GL_ONE, GL_ZERO);
    g->LogicOp(GL_COPY);
    gls_say(e, mode == GL_SET, "GL_LOGIC_OP_MODE", "%x", (unsigned)mode);
    gls_check(e, "the sixteen operations over two colours, blending on");
}

/* dithering comes before the logic operation (4.1.9, 4.1.10): GL_XOR
 * twice gives the picture back, GL_COPY gives the dithered colour */
static void s_dither(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    int x, y, k, same = 1;
    double c[4];
    cls(e);
    g->Begin(GL_POINTS);                /* a destination of distinct colours */
    for (y = 0; y < e->h; y++)
        for (x = 0; x < e->w; x++) {
            c[0] = ((x * 37 + y * 11) & 255) / 255.0;
            c[1] = ((x * 5 + y * 71) & 255) / 255.0;
            c[2] = ((x * 113 + y * 29) & 255) / 255.0;
            c[3] = 1.0;
            g->Color4f((GLfloat)c[0], (GLfloat)c[1], (GLfloat)c[2], 1.0f);
            gls_vtx(e, x + 0.5, y + 0.5);
            gls_m_set(e, x, y, c, 1);
        }
    g->End();
    g->Enable(GL_DITHER);
    g->Enable(GL_COLOR_LOGIC_OP);
    g->LogicOp(GL_XOR);
    g->Color4f(0.4f, 0.7f, 0.3f, 1.0f);
    g->Rectf(2.0f, 2.0f, 30.0f, 22.0f);
    g->Rectf(2.0f, 2.0f, 30.0f, 22.0f);
    gls_check(e, "GL_XOR twice with dithering on: the destination again");
    /* GL_COPY: the same pixels as without the operation (cells 4 apart:
     * the dither's phase) */
    g->LogicOp(GL_COPY);
    g->Color4f(0.41f, 0.63f, 0.27f, 0.5f);
    g->Rectf(32.0f, 4.0f, 48.0f, 20.0f);
    g->Disable(GL_COLOR_LOGIC_OP);
    g->Rectf(48.0f, 4.0f, 64.0f, 20.0f);
    g->Disable(GL_DITHER);
    gls_read_all(e);
    for (y = 4; y < 20; y++)
        for (x = 32; x < 48; x++)
            for (k = 0; k < 4; k++) {
                int a = gls_got[(y * e->w + x) * 4 + k], b = gls_got[(y * e->w + x + 16) * 4 + k];
                if (a != b) same = 0;
            }
    gls_say(e, same, "GL_COPY with dithering: the dithered colour", "%s to the cell drawn without the operation",
            same ? "equal" : "not equal");
}

/* ------------------------------------------------------------ edge flags (2.6.2, 3.5.4) */

/* a polygon of n vertices at pixel centres in GL_LINE: the edges whose
 * first vertex is flagged, the corners not judged */
static void m_outline(struct gls *e, const double (*v)[2], const GLboolean *f, int n, const double *c)
{
    int i;
    for (i = 0; i < n; i++)
        if (f[i]) m_seg(e, v[i][0], v[i][1], v[(i + 1) % n][0], v[(i + 1) % n][1], c);
    for (i = 0; i < n; i++) m_dc_around(e, v[i][0], v[i][1], 1.0);
}

static void draw_flagged(struct gls *e, GLenum prim, const double (*v)[2], const GLboolean *f, int n)
{
    int i;
    e->gl.Begin(prim);
    for (i = 0; i < n; i++) {
        e->gl.EdgeFlag(f[i]);
        gls_vtx(e, v[i][0], v[i][1]);
    }
    e->gl.End();
    e->gl.EdgeFlag(GL_TRUE);
}

static const double tri_v[3][2] = { { 6.5, 6.5 }, { 40.5, 6.5 }, { 6.5, 40.5 } };
static const GLboolean tri_f[3] = { GL_TRUE, GL_FALSE, GL_TRUE };
/* two quadrilaterals sharing an edge flagged off in both */
static const double quad_v[8][2] = { { 6.5, 6.5 }, { 30.5, 6.5 }, { 30.5, 30.5 }, { 6.5, 30.5 },
                                     { 30.5, 6.5 }, { 54.5, 6.5 }, { 54.5, 30.5 }, { 30.5, 30.5 } };
static const GLboolean quad_f[8] = { GL_TRUE, GL_FALSE, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE };
static const double poly_v[5][2] = { { 6.5, 6.5 }, { 40.5, 6.5 }, { 56.5, 22.5 }, { 40.5, 40.5 }, { 6.5, 40.5 } };
static const GLboolean poly_f[5] = { GL_TRUE, GL_FALSE, GL_TRUE, GL_TRUE, GL_FALSE };

static void s_edge_triangles(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    double c[4];
    GLubyte cb[4];
    GLint v = -1;
    int i;
    g->PolygonMode(GL_FRONT_AND_BACK, GL_LINE);
    cls(e);
    gls_colour_of(1, c, cb);
    gls_col(e, cb);
    draw_flagged(e, GL_TRIANGLES, tri_v, tri_f, 3);
    m_outline(e, tri_v, tri_f, 3, c);
    gls_check(e, "GL_TRIANGLES in GL_LINE: the second edge off");
    /* the flag is per vertex as specified, and the current flag stays */
    g->EdgeFlag(GL_FALSE);
    g->GetIntegerv(GL_EDGE_FLAG, &v);
    gls_say(e, v == GL_FALSE, "GL_EDGE_FLAG", "%d", v);
    cls(e);
    g->Begin(GL_TRIANGLES);             /* every edge off: nothing */
    for (i = 0; i < 3; i++) gls_vtx(e, tri_v[i][0], tri_v[i][1]);
    g->End();
    g->EdgeFlag(GL_TRUE);
    gls_check(e, "every flag FALSE: no edge");
    /* GL_POINT: the vertices that start a boundary edge */
    g->PolygonMode(GL_FRONT_AND_BACK, GL_POINT);
    cls(e);
    draw_flagged(e, GL_TRIANGLES, tri_v, tri_f, 3);
    for (i = 0; i < 3; i++)
        if (tri_f[i]) gls_m_set(e, (int)tri_v[i][0], (int)tri_v[i][1], c, 1);
    gls_check(e, "GL_TRIANGLES in GL_POINT: the flagged vertices");
    /* fill: flags change nothing */
    g->PolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    cls(e);
    draw_flagged(e, GL_TRIANGLES, tri_v, tri_f, 3);
    {
        struct mv a = gls_wv(tri_v[0][0], tri_v[0][1], c), b = gls_wv(tri_v[1][0], tri_v[1][1], c),
                  d = gls_wv(tri_v[2][0], tri_v[2][1], c);
        gls_m_tri(e, &a, &b, &d, c);
    }
    gls_check(e, "GL_FILL: the flags change nothing");
}

static void s_edge_quads(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    double c[4];
    GLubyte cb[4];
    g->PolygonMode(GL_FRONT_AND_BACK, GL_LINE);
    cls(e);
    gls_colour_of(2, c, cb);
    gls_col(e, cb);
    draw_flagged(e, GL_QUADS, quad_v, quad_f, 8);
    m_outline(e, quad_v, quad_f, 4, c);
    m_outline(e, quad_v + 4, quad_f + 4, 4, c);
    g->PolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    gls_check(e, "GL_QUADS in GL_LINE: the shared edge off in both");
}

static void s_edge_polygon(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    double c[4];
    GLubyte cb[4];
    int i;
    g->PolygonMode(GL_FRONT_AND_BACK, GL_LINE);
    cls(e);
    gls_colour_of(3, c, cb);
    gls_col(e, cb);
    draw_flagged(e, GL_POLYGON, poly_v, poly_f, 5);
    m_outline(e, poly_v, poly_f, 5, c);
    gls_check(e, "GL_POLYGON in GL_LINE: two edges off");
    g->PolygonMode(GL_FRONT_AND_BACK, GL_POINT);
    cls(e);
    draw_flagged(e, GL_POLYGON, poly_v, poly_f, 5);
    for (i = 0; i < 5; i++)
        if (poly_f[i]) gls_m_set(e, (int)poly_v[i][0], (int)poly_v[i][1], c, 1);
    g->PolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    gls_check(e, "GL_POLYGON in GL_POINT: the flagged vertices");
}

/* the edge flag array (2.8) by glDrawArrays, glDrawElements and
 * glArrayElement; the current flag where the array is off; strips have
 * no edge flags */
static void s_edge_arrays(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static GLfloat v[8][2];
    static const GLuint ix[8] = { 4, 5, 6, 7, 0, 1, 2, 3 };
    double c[4];
    GLubyte cb[4];
    int i, k, lit = 0, n = 0;
    for (i = 0; i < 8; i++) {
        v[i][0] = (GLfloat)quad_v[i][0];
        v[i][1] = (GLfloat)quad_v[i][1];
    }
    g->VertexPointer(2, GL_FLOAT, 0, v);
    g->EdgeFlagPointer(0, quad_f);
    g->EnableClientState(GL_VERTEX_ARRAY);
    g->EnableClientState(GL_EDGE_FLAG_ARRAY);
    g->PolygonMode(GL_FRONT_AND_BACK, GL_LINE);
    gls_colour_of(4, c, cb);
    for (k = 0; k < 3; k++) {
        static const char *const how[3] = { "glDrawArrays", "glDrawElements", "glArrayElement" };
        cls(e);
        gls_col(e, cb);
        if (k == 0) g->DrawArrays(GL_QUADS, 0, 8);
        if (k == 1) g->DrawElements(GL_QUADS, 8, GL_UNSIGNED_INT, ix);
        if (k == 2) {
            g->Begin(GL_QUADS);
            for (i = 0; i < 8; i++) g->ArrayElement(i);
            g->End();
            g->EdgeFlag(GL_TRUE);
        }
        m_outline(e, quad_v, quad_f, 4, c);
        m_outline(e, quad_v + 4, quad_f + 4, 4, c);
        gls_check(e, how[k]);
    }
    /* the array off, the current flag FALSE: no edge of a quadrilateral */
    g->DisableClientState(GL_EDGE_FLAG_ARRAY);
    g->EdgeFlag(GL_FALSE);
    cls(e);
    gls_col(e, cb);
    g->DrawArrays(GL_QUADS, 0, 8);
    gls_check(e, "the array off, glEdgeFlag(GL_FALSE): no edge");
    /* a strip: every edge, whatever the flag */
    cls(e);
    v[0][0] = 6.5f; v[0][1] = 6.5f;
    v[1][0] = 6.5f; v[1][1] = 30.5f;
    v[2][0] = 30.5f; v[2][1] = 6.5f;
    v[3][0] = 30.5f; v[3][1] = 30.5f;
    g->DrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    g->EdgeFlag(GL_TRUE);
    m_seg(e, 6.5, 6.5, 30.5, 6.5, c);
    m_seg(e, 30.5, 6.5, 30.5, 30.5, c);
    m_seg(e, 30.5, 30.5, 6.5, 30.5, c);
    m_seg(e, 6.5, 30.5, 6.5, 6.5, c);
    for (i = 0; i < 4; i++) m_dc_around(e, v[i][0], v[i][1], 1.0);
    for (i = 6; i <= 31; i++) {         /* the diagonal: the model does not place it */
        gls_m_dc(e, i, 36 - i); gls_m_dc(e, i, 37 - i); gls_m_dc(e, i, 35 - i);
    }
    gls_check(e, "GL_TRIANGLE_STRIP, glEdgeFlag(GL_FALSE): the outline");
    gls_read_all(e);
    for (i = 10; i <= 27; i++, n++) {
        int px = i, py = 36 - i, d, hit = 0;
        for (d = -1; d <= 1; d++)
            if (gls_got[((py + d) * e->w + px) * 4 + 0] || gls_got[((py + d) * e->w + px) * 4 + 1] ||
                gls_got[((py + d) * e->w + px) * 4 + 2])
                hit = 1;
        lit += hit;
    }
    gls_say(e, lit == n, "GL_TRIANGLE_STRIP: its inner edge drawn", "%d of %d columns", lit, n);
    g->PolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    g->DisableClientState(GL_VERTEX_ARRAY);
}

/* ------------------------------------------------------------ wide lines and points (3.3, 3.4.2) */

/* a point of size `size` at (x, y): 3.3's square of round(size) pixels
 * (centred on the pixel's centre for an odd width, on the nearest pixel
 * corner for an even one); forced FSAA: the samples inside the square of
 * side `size` centred on the point (the D3D raster rule, docs/hw/3d.md
 * "In OpenGL") */
static void m_point(struct gls *e, double x, double y, double size, const double *c)
{
    int ms = gls_ms_n(), w = round_w(size), i, j, k;
    if (ms > 1) {
        double hs = size * 0.5;
        for (j = (int)flo(y - hs) - 1; j <= (int)flo(y + hs) + 1; j++)
            for (i = (int)flo(x - hs) - 1; i <= (int)flo(x + hs) + 1; i++) {
                double ds[16];
                for (k = 0; k < ms; k++) {
                    double dx = hs - absd(i + gls_ms_off[k][0] - x), dy = hs - absd(j + gls_ms_off[k][1] - y);
                    ds[k] = dx < dy ? dx : dy;
                }
                gls_m_cover(e, i, j, ds, c, 1);
            }
        return;
    }
    {
        int x0 = (w & 1) ? (int)flo(x) - (w - 1) / 2 : (int)flo(x + 0.5) - w / 2;
        int y0 = (w & 1) ? (int)flo(y) - (w - 1) / 2 : (int)flo(y + 0.5) - w / 2;
        for (j = y0; j < y0 + w; j++)
            for (i = x0; i < x0 + w; i++) gls_m_set(e, i, j, c, 1);
    }
}

static void point(struct gls *e, double x, double y, double size)
{
    e->gl.PointSize((GLfloat)size);
    e->gl.Begin(GL_POINTS);
    gls_vtx(e, x, y);
    e->gl.End();
}

static void line(struct gls *e, double x0, double y0, double x1, double y1, double w)
{
    e->gl.LineWidth((GLfloat)w);
    e->gl.Begin(GL_LINES);
    gls_vtx(e, x0, y0);
    gls_vtx(e, x1, y1);
    e->gl.End();
}

static void s_wide_lines(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLfloat r[2] = { 0, 0 }, gr = 0;
    double c[4];
    GLubyte cb[4];
    int s = 0;
    g->GetFloatv(GL_LINE_WIDTH_RANGE, r);
    g->GetFloatv(GL_LINE_WIDTH_GRANULARITY, &gr);
    gls_say(e, r[0] == 1.0f && r[1] == 10.0f && gr == 0.125f, "GL_LINE_WIDTH_RANGE, _GRANULARITY",
            "%d..%d, %d/1000", (int)r[0], (int)r[1], (int)(gr * 1000 + 0.5f));
    /* GL 1.2 (3.4): these lines are aliased, clamped to GL_ALIASED_LINE_WIDTH_RANGE's top; gl/ answers
     * the smooth range (GL 1.1's GL_LINE_WIDTH_RANGE, 1.2's GL_SMOOTH_LINE_WIDTH_RANGE) */
    if (e->core >= 12) {
        GLfloat a[2] = { 0, 0 };
        g->GetFloatv(GL_ALIASED_LINE_WIDTH_RANGE, a);
        gls_say(e, a[0] == 1.0f && a[1] == r[1], "GL_ALIASED_LINE_WIDTH_RANGE", "%d..%d", (int)a[0], (int)a[1]);
        r[1] = a[1];
    }
    cls(e);
    gls_colour_of(1, c, cb);
    gls_col(e, cb);
    line(e, 4.5, 6.5, 40.5, 6.5, 3);
    m_wline(e, 4.5, 6.5, 40.5, 6.5, 3, c, 0xffffu, 1, &s);
    line(e, 4.5, 14.3, 40.5, 14.3, 2);
    m_wline(e, 4.5, 14.3, 40.5, 14.3, 2, c, 0xffffu, 1, &s);
    line(e, 4.5, 22.5, 40.5, 22.5, 5);
    m_wline(e, 4.5, 22.5, 40.5, 22.5, 5, c, 0xffffu, 1, &s);
    gls_colour_of(2, c, cb);
    gls_col(e, cb);
    line(e, 50.3, 4.5, 50.3, 40.5, 4);
    m_wline(e, 50.3, 4.5, 50.3, 40.5, 4, c, 0xffffu, 1, &s);
    gls_colour_of(3, c, cb);
    gls_col(e, cb);
    line(e, 4.5, 36.7, 40.5, 36.7, 10);
    m_wline(e, 4.5, 36.7, 40.5, 36.7, 10, c, 0xffffu, 1, &s);
    gls_check(e, "widths 3, 2, 5, 4 (y-major) and 10");
    cls(e);
    gls_colour_of(4, c, cb);
    gls_col(e, cb);
    line(e, 4.5, 4.3, 44.5, 20.1, 3);   /* x-major and y-major slopes */
    m_wline(e, 4.5, 4.3, 44.5, 20.1, 3, c, 0xffffu, 1, &s);
    line(e, 52.3, 4.5, 40.1, 44.5, 4);
    m_wline(e, 52.3, 4.5, 40.1, 44.5, 4, c, 0xffffu, 1, &s);
    line(e, 4.5, 40.7, 30.5, 26.7, 12); /* clamped to the (aliased) range's top, 10 */
    m_wline(e, 4.5, 40.7, 30.5, 26.7, r[1] < 12 ? r[1] : 12, c, 0xffffu, 1, &s);
    gls_check(e, "sloped widths 3 and 4, 12 clamped to 10");
    /* 3.4.2: an aliased width is rounded to the nearest integer */
    cls(e);
    gls_colour_of(5, c, cb);
    gls_col(e, cb);
    line(e, 4.5, 8.5, 40.5, 8.5, 2.6);
    m_wline(e, 4.5, 8.5, 40.5, 8.5, 2.6, c, 0xffffu, 1, &s);
    line(e, 4.5, 20.3, 40.5, 20.3, 2.4);
    m_wline(e, 4.5, 20.3, 40.5, 20.3, 2.4, c, 0xffffu, 1, &s);
    line(e, 4.5, 32.5, 40.5, 32.5, 0.6);
    m_wline(e, 4.5, 32.5, 40.5, 32.5, 0.6, c, 0xffffu, 1, &s);
    g->LineWidth(1.0f);
    gls_check(e, "widths 2.6, 2.4 and 0.6");
}

static void s_wide_points(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const double p[8][3] = { { 8.3, 8.7, 3 }, { 20.3, 8.7, 4 }, { 34.6, 9.2, 5 }, { 50.2, 10.4, 6 },
                                    { 8.3, 30.3, 2 }, { 25.3, 30.7, 7.4 }, { 42.7, 28.2, 9.6 }, { 56.4, 38.6, 1.4 } };
    GLfloat r[2] = { 0, 0 }, gr = 0;
    double c[4];
    GLubyte cb[4];
    int i;
    g->GetFloatv(GL_POINT_SIZE_RANGE, r);
    g->GetFloatv(GL_POINT_SIZE_GRANULARITY, &gr);
    gls_say(e, r[0] == 1.0f && r[1] == 64.0f && gr == 0.0625f, "GL_POINT_SIZE_RANGE, _GRANULARITY",
            "%d..%d, %d/10000", (int)r[0], (int)r[1], (int)(gr * 10000 + 0.5f));
    /* GL 1.2 (3.3): these points are aliased, clamped to GL_ALIASED_POINT_SIZE_RANGE's top (as lines above) */
    if (e->core >= 12) {
        GLfloat a[2] = { 0, 0 };
        g->GetFloatv(GL_ALIASED_POINT_SIZE_RANGE, a);
        gls_say(e, a[0] == 1.0f && a[1] == r[1], "GL_ALIASED_POINT_SIZE_RANGE", "%d..%d", (int)a[0], (int)a[1]);
        r[1] = a[1];
    }
    cls(e);
    for (i = 0; i < 8; i++) {
        gls_colour_of(i + 1, c, cb);
        gls_col(e, cb);
        point(e, p[i][0], p[i][1], p[i][2]);
        m_point(e, p[i][0], p[i][1], p[i][2], c);
    }
    gls_check(e, "sizes 3, 4, 5, 6, 2, 7.4, 9.6, 1.4");
    /* the largest, and a size beyond it clamped (3.3) */
    cls(e);
    gls_colour_of(2, c, cb);
    gls_col(e, cb);
    point(e, 32.0, 24.0, 64);
    m_point(e, 32.0, 24.0, 64, c);
    gls_check(e, "size 64 over the drawable");
    cls(e);
    gls_col(e, cb);
    point(e, 20.0, 12.0, 70);
    m_point(e, 20.0, 12.0, r[1] < 70 ? r[1] : 70, c);
    g->PointSize(1.0f);
    gls_check(e, "size 70 clamped to the (aliased) range's top, 64");
}

/* Smooth lines and points (3.3.2, 3.4.3): white drawn with GL_SRC_ALPHA,
 * GL_ONE over black, so that a pixel's red is its coverage; judged by the
 * sum of the coverage against the primitive's area (a rectangle of the
 * width along the segment, a disc of the size; under forced FSAA the
 * multisample rectangle and square, smoothing being off), by partly
 * covered pixels (smoothing at one sample), by nothing lit beyond 1.5
 * pixels of the primitive and by full coverage inside it */
struct cov { double sum; int partial, stray, full, inner; };

static void coverage(struct gls *e, double x0, double y0, double x1, double y1, double rad, double irad, int disc,
                     struct cov *o)
{
    double dx = x1 - x0, dy = y1 - y0, len = sqr_root(dx * dx + dy * dy);
    int x, y;
    gls_read_all(e);
    o->sum = 0;
    o->partial = o->stray = o->full = o->inner = 0;
    for (y = 0; y < e->h; y++)
        for (x = 0; x < e->w; x++) {
            int v = gls_got[(y * e->w + x) * 4];
            double px = x + 0.5 - x0, py = y + 0.5 - y0, d, along = 0;
            if (disc) {
                d = sqr_root(px * px + py * py);
            } else {
                along = len > 0 ? (px * dx + py * dy) / len : 0;
                d = len > 0 ? absd(px * -dy + py * dx) / len : 0;
                if (along < 0) d = d > -along ? d : -along;
                if (along > len) d = d > along - len ? d : along - len;
            }
            o->sum += v / 255.0;
            if (v > 8 && v < 247) o->partial++;
            if (v && d > rad + 1.5) o->stray++;
            if (d < irad - 1.5 && (disc || (along > 1.5 && along < len - 1.5))) {
                o->inner++;
                if (v >= 230) o->full++;
            }
        }
}

static int near_area(double sum, double area)
{
    double t = area * 0.12 + 2.0;
    return sum > area - t && sum < area + t;
}

static void smooth_setup(struct gls *e)
{
    e->gl.Enable(GL_BLEND);
    e->gl.BlendFunc(GL_SRC_ALPHA, GL_ONE);
    e->gl.Color4ub(255, 255, 255, 255);
}

static void smooth_end(struct gls *e)
{
    e->gl.Disable(GL_BLEND);
    e->gl.BlendFunc(GL_ONE, GL_ZERO);
    e->gl.LineWidth(1.0f);
    e->gl.PointSize(1.0f);
    e->gl.Disable(GL_LINE_SMOOTH);
    e->gl.Disable(GL_POINT_SMOOTH);
}

static void s_smooth_lines(struct gls *e)
{
    static const char *const nm[5] = { "width 1", "width 3", "width 2.5", "width 2, sloped", "width 5, y-major" };
    static const double l[5][5] = { { 4.5, 8.5, 44.5, 8.5, 1 }, { 4.5, 18.3, 44.5, 18.3, 3 }, { 4.5, 28.5, 44.5, 28.5, 2.5 },
                                    { 6.0, 32.0, 44.0, 44.0, 2 }, { 50.2, 4.0, 56.8, 44.0, 5 } };
    double sums[3];
    struct cov o;
    int i;
    e->gl.Enable(GL_LINE_SMOOTH);
    e->gl.Hint(GL_LINE_SMOOTH_HINT, GL_NICEST);
    smooth_setup(e);
    for (i = 0; i < 5; i++) {
        double dx = l[i][2] - l[i][0], dy = l[i][3] - l[i][1], area = l[i][4] * sqr_root(dx * dx + dy * dy);
        int ok;
        cls(e);
        line(e, l[i][0], l[i][1], l[i][2], l[i][3], l[i][4]);
        coverage(e, l[i][0], l[i][1], l[i][2], l[i][3], l[i][4] * 0.5, l[i][4] * 0.5, 0, &o);
        ok = near_area(o.sum, area) && o.partial > 0 && !o.stray && o.full == o.inner;
        gls_say(e, ok, nm[i], "coverage %d/100 of an area of %d/100, %d pixels in part, %d stray, %d of %d inside full",
                (int)(o.sum * 100 + 0.5), (int)(area * 100 + 0.5), o.partial, o.stray, o.full, o.inner);
    }
    /* widths a tenth apart cover more each (GL_LINE_WIDTH_GRANULARITY) */
    for (i = 0; i < 3; i++) {
        double w = 2.0 + 0.125 * i;
        cls(e);
        line(e, 4.5, 20.3, 44.5, 20.3, w);
        coverage(e, 4.5, 20.3, 44.5, 20.3, w * 0.5, w * 0.5, 0, &o);
        sums[i] = o.sum;
    }
    {   /* the granularity the card takes (a note: docs/history/plans/gl11-plan.md M5) */
        char t[256];
        unsigned n = 0, k;
        double prev = -1;
        for (k = 0; k <= 20; k++) {
            double w = 2.0 + 0.05 * k;
            cls(e);
            line(e, 4.5, 20.3, 44.5, 20.3, w);
            coverage(e, 4.5, 20.3, 44.5, 20.3, w * 0.5, w * 0.5, 0, &o);
            if (o.sum != prev && n + 12 < sizeof t) {
                unsigned v = (unsigned)(w * 100 + 0.5);
                t[n++] = ' ';
                t[n++] = (char)('0' + v / 100);
                t[n++] = '.';
                t[n++] = (char)('0' + v / 10 % 10);
                t[n++] = (char)('0' + v % 10);
            }
            prev = o.sum;
        }
        t[n] = 0;
        gls_note(e, "smooth line widths from 2 by 0.05 where the coverage changes:%s", t);
    }
    /* the card takes a smooth width in eighths of a pixel, truncated
     * (2.1 draws as 2, 2.15 as 2.125: GL_LINE_WIDTH_GRANULARITY 0.125); the
     * multisampled lines of forced FSAA, not smoothed, in coarser steps */
    if (gls_ms_n() > 1)
        gls_note(e, "widths 2, 2.125, 2.25 under forced FSAA: coverage %d, %d, %d (/100), not judged",
                 (int)(sums[0] * 100 + 0.5), (int)(sums[1] * 100 + 0.5), (int)(sums[2] * 100 + 0.5));
    else
        gls_say(e, sums[0] < sums[1] && sums[1] < sums[2], "widths 2, 2.125, 2.25", "coverage %d, %d, %d (/100)",
                (int)(sums[0] * 100 + 0.5), (int)(sums[1] * 100 + 0.5), (int)(sums[2] * 100 + 0.5));
    e->gl.Hint(GL_LINE_SMOOTH_HINT, GL_DONT_CARE);
    smooth_end(e);
}

static void s_smooth_points(struct gls *e)
{
    static const double p[4][3] = { { 12.3, 12.6, 3 }, { 32.5, 12.5, 6 }, { 50.2, 16.7, 10.5 }, { 20.4, 34.1, 16 } };
    double sums[3];
    struct cov o;
    int i, ms = gls_ms_n() > 1;
    e->gl.Enable(GL_POINT_SMOOTH);
    smooth_setup(e);
    for (i = 0; i < 4; i++) {
        double r = p[i][2] * 0.5, area = ms ? p[i][2] * p[i][2] : 3.14159265358979 * r * r;
        cls(e);
        point(e, p[i][0], p[i][1], p[i][2]);
        coverage(e, p[i][0], p[i][1], p[i][0], p[i][1], ms ? r * 1.4143 : r, r, 1, &o);
        gls_say(e, near_area(o.sum, area) && (ms || o.partial > 0) && !o.stray && o.full == o.inner, "a point",
                "size %d/10: coverage %d/100 of an area of %d/100, %d pixels in part, %d stray, %d of %d inside full",
                (int)(p[i][2] * 10 + 0.5), (int)(o.sum * 100 + 0.5), (int)(area * 100 + 0.5), o.partial, o.stray, o.full,
                o.inner);
    }
    for (i = 0; i < 3; i++) {           /* GL_POINT_SIZE_GRANULARITY */
        double s = 20.0 + 0.0625 * i;
        cls(e);
        point(e, 31.7, 23.6, s);
        coverage(e, 31.7, 23.6, 31.7, 23.6, s * 0.75, s * 0.5, 1, &o);
        sums[i] = o.sum;
    }
    {   /* the granularity the card takes (a note: docs/history/plans/gl11-plan.md M5) */
        char t[256];
        unsigned n = 0, k;
        double prev = -1;
        for (k = 0; k <= 20; k++) {
            double sz = 20.0 + 0.05 * k;
            cls(e);
            point(e, 31.7, 23.6, sz);
            coverage(e, 31.7, 23.6, 31.7, 23.6, sz * 0.75, sz * 0.5, 1, &o);
            if (o.sum != prev && n + 12 < sizeof t) {
                unsigned v = (unsigned)(sz * 100 + 0.5);
                t[n++] = ' ';
                t[n++] = (char)('0' + v / 1000);
                t[n++] = (char)('0' + v / 100 % 10);
                t[n++] = '.';
                t[n++] = (char)('0' + v / 10 % 10);
                t[n++] = (char)('0' + v % 10);
            }
            prev = o.sum;
        }
        t[n] = 0;
        gls_note(e, "smooth point sizes from 20 by 0.05 where the coverage changes:%s", t);
    }
    /* the card takes a smooth size in sixteenths, truncated
     * (GL_POINT_SIZE_GRANULARITY 0.0625); the multisampled points of forced
     * FSAA, not smoothed, in coarser steps */
    if (ms)
        gls_note(e, "sizes 20, 20.0625, 20.125 under forced FSAA: coverage %d, %d, %d (/100), not judged",
                 (int)(sums[0] * 100 + 0.5), (int)(sums[1] * 100 + 0.5), (int)(sums[2] * 100 + 0.5));
    else
        gls_say(e, sums[0] < sums[1] && sums[1] < sums[2], "sizes 20, 20.0625, 20.125", "coverage %d, %d, %d (/100)",
                (int)(sums[0] * 100 + 0.5), (int)(sums[1] * 100 + 0.5), (int)(sums[2] * 100 + 0.5));
    smooth_end(e);
}

/* GL_POLYGON_SMOOTH (3.5.6): a triangle's coverage as for the lines;
 * then a quadrilateral of two triangles drawn front to back with
 * GL_SRC_ALPHA_SATURATE, GL_ONE (GL's recipe), whose shared edge must not
 * show (docs/history/plans/gl11-plan.md M9) */
static void s_smooth_polygons(struct gls *e)
{
    static const double t[3][2] = { { 6.3, 5.7 }, { 54.6, 12.2 }, { 21.1, 41.8 } };
    struct cov o;
    double area = 0.5 * absd((t[1][0] - t[0][0]) * (t[2][1] - t[0][1]) - (t[2][0] - t[0][0]) * (t[1][1] - t[0][1]));
    int x, y, inside = 0, full = 0, part = 0, stray = 0, ms = gls_ms_n() > 1;
    double sum = 0;
    e->gl.Enable(GL_POLYGON_SMOOTH);
    smooth_setup(e);
    cls(e);
    e->gl.Begin(GL_TRIANGLES);
    for (x = 0; x < 3; x++) gls_vtx(e, t[x][0], t[x][1]);
    e->gl.End();
    gls_read_all(e);
    (void)o;
    for (y = 0; y < e->h; y++)
        for (x = 0; x < e->w; x++) {
            int v = gls_got[(y * e->w + x) * 4], k;
            double d = 1e9, px = x + 0.5, py = y + 0.5;
            for (k = 0; k < 3; k++) {   /* signed distance to each edge, positive inside (counter-clockwise) */
                const double *a = t[k], *b = t[(k + 1) % 3];
                double ex = b[0] - a[0], ey = b[1] - a[1], l = sqr_root(ex * ex + ey * ey);
                double s = (ex * (py - a[1]) - ey * (px - a[0])) / l;
                if (s < d) d = s;
            }
            sum += v / 255.0;
            if (v > 8 && v < 247) part++;
            if (v && d < -1.5) stray++;
            if (d > 1.5) {
                inside++;
                full += v >= 230;
            }
        }
    gls_say(e, near_area(sum, area) && (ms || part > 0) && !stray && full == inside, "a triangle",
            "coverage %d/100 of an area of %d/100, %d pixels in part, %d stray, %d of %d inside full",
            (int)(sum * 100 + 0.5), (int)(area * 100 + 0.5), part, stray, full, inside);
    /* two triangles sharing a diagonal, GL_SRC_ALPHA_SATURATE, GL_ONE
     * over a destination alpha of 0 (the recipe needs alpha bits) */
    if (!e->abits) {
        gls_note(e, "no destination alpha: GL_SRC_ALPHA_SATURATE's recipe not tried");
        e->gl.Disable(GL_POLYGON_SMOOTH);
        smooth_end(e);
        return;
    }
    gls_clear_to(e, 0, 0, 0, 0);
    e->gl.BlendFunc(GL_SRC_ALPHA_SATURATE, GL_ONE);
    e->gl.Begin(GL_TRIANGLES);
    gls_vtx(e, 8.2, 6.3); gls_vtx(e, 52.7, 6.3); gls_vtx(e, 52.7, 40.6);
    gls_vtx(e, 8.2, 6.3); gls_vtx(e, 52.7, 40.6); gls_vtx(e, 8.2, 40.6);
    e->gl.End();
    gls_read_all(e);
    inside = full = 0;
    for (y = 8; y < 39; y++)
        for (x = 10; x < 51; x++) {
            inside++;
            full += gls_got[(y * e->w + x) * 4] >= 230;
        }
    gls_say(e, full == inside, "two triangles, GL_SRC_ALPHA_SATURATE: no seam", "%d of %d inside full", full, inside);
    e->gl.Disable(GL_POLYGON_SMOOTH);
    smooth_end(e);
}

/* ------------------------------------------------------------ the stencil clear under a mask (4.2.3) */

static void s_clear_mask(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static unsigned char st[GLS_MAX_W * GLS_MAX_H + 64];
    int x, y, wrong = 0, want_in, want_out, i;
    GLubyte cb[4];
    double c[4];
    if (!e->sbits) {
        gls_note(e, "no stencil buffer");
        return;
    }
    cls(e);
    g->ClearStencil(0x5a);
    g->Clear(GL_STENCIL_BUFFER_BIT);
    g->StencilMask(0x0f);
    g->ClearStencil(0xa5);
    g->Clear(GL_STENCIL_BUFFER_BIT);    /* 0x5a & 0xf0 | 0xa5 & 0x0f = 0x55 */
    g->Enable(GL_SCISSOR_TEST);
    g->Scissor(10, 8, 30, 20);
    g->StencilMask(0xc3);
    g->ClearStencil(0xff);
    g->Clear(GL_STENCIL_BUFFER_BIT | GL_COLOR_BUFFER_BIT);   /* inside: 0x55 | 0xc3 = 0xd7 */
    g->StencilMask(0);
    g->ClearStencil(0);
    g->Clear(GL_STENCIL_BUFFER_BIT);    /* nothing */
    g->Disable(GL_SCISSOR_TEST);
    g->StencilMask(~0u);
    want_in = 0xd7;
    want_out = 0x55;
    g->PixelStorei(GL_PACK_ALIGNMENT, 1);
    g->ReadPixels(0, 0, e->w, e->h, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, st);
    g->PixelStorei(GL_PACK_ALIGNMENT, 4);
    for (y = 0; y < e->h; y++)
        for (x = 0; x < e->w; x++) {
            int in = x >= 10 && x < 40 && y >= 8 && y < 28;
            if (st[y * e->w + x] != (in ? want_in : want_out)) wrong++;
        }
    gls_say(e, !wrong, "stencil values", "%d of %d wrong (one: %x, want %x)", wrong, e->w * e->h, st[0], want_out);
    /* the state after the clears: a draw tests and writes under its own masks */
    g->Enable(GL_STENCIL_TEST);
    g->StencilFunc(GL_EQUAL, 0x15, 0x3f);       /* 0x55 & 0x3f = 0x15; 0xd7 & 0x3f = 0x17 */
    g->StencilOp(GL_KEEP, GL_KEEP, GL_INVERT);
    g->StencilMask(0xf0);
    gls_colour_of(2, c, cb);
    gls_col(e, cb);
    g->Rectf(0.0f, 0.0f, (GLfloat)e->w, (GLfloat)e->h);
    g->Disable(GL_STENCIL_TEST);
    g->StencilMask(~0u);
    g->StencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    g->StencilFunc(GL_ALWAYS, 0, ~0u);
    for (y = 0; y < e->h; y++)
        for (x = 0; x < e->w; x++)
            if (!(x >= 10 && x < 40 && y >= 8 && y < 28)) gls_m_set(e, x, y, c, 1);
    gls_check(e, "a draw after the clears: the test's own masks");
    g->PixelStorei(GL_PACK_ALIGNMENT, 1);
    g->ReadPixels(0, 0, e->w, e->h, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, st);
    g->PixelStorei(GL_PACK_ALIGNMENT, 4);
    for (wrong = 0, i = 0; i < e->w * e->h; i++) {
        int in = (i % e->w) >= 10 && (i % e->w) < 40 && (i / e->w) >= 8 && (i / e->w) < 28;
        if (st[i] != (in ? want_in : (want_out ^ 0xf0))) wrong++;
    }
    gls_say(e, !wrong, "stencil after the draw", "%d of %d wrong", wrong, e->w * e->h);
    g->ClearStencil(0);
}

/* ------------------------------------------------------------ the table */

const struct gls_scene gls_scenes_raster[] = {
    { "stipple", "polygon", s_polygon },
    { "stipple", "polygon-anchor", s_polygon_anchor },
    { "stipple", "line", s_line },
    { "stipple", "line-strip", s_line_strip },
    { "stipple", "line-factor", s_line_factor },
    { "stipple", "line-polymode", s_line_polymode },
    { "logicop", "ops", s_ops },
    { "logicop", "dither", s_dither },
    { "edgeflag", "triangles", s_edge_triangles },
    { "edgeflag", "quads", s_edge_quads },
    { "edgeflag", "polygon", s_edge_polygon },
    { "edgeflag", "arrays", s_edge_arrays },
    { "wide", "lines", s_wide_lines },
    { "wide", "points", s_wide_points },
    { "wide", "smooth-lines", s_smooth_lines },
    { "wide", "smooth-points", s_smooth_points },
    { "wide", "smooth-polygons", s_smooth_polygons },
    { "stencil", "clear-mask", s_clear_mask },
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial
 * values (tables 6.5, 6.11, 6.12, 6.15) */
void gls_reset_raster(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLubyte ones[128];
    int i;
    for (i = 0; i < 128; i++) ones[i] = 0xff;
    g->LineWidth(1.0f);
    g->PointSize(1.0f);
    g->Disable(GL_LINE_SMOOTH);
    g->Disable(GL_POINT_SMOOTH);
    g->Disable(GL_POLYGON_SMOOTH);
    g->Disable(GL_LINE_STIPPLE);
    g->Disable(GL_POLYGON_STIPPLE);
    g->Disable(GL_COLOR_LOGIC_OP);
    g->LineStipple(1, 0xffff);
    g->PolygonStipple(ones);
    g->LogicOp(GL_COPY);
    g->EdgeFlag(GL_TRUE);
    g->DisableClientState(GL_EDGE_FLAG_ARRAY);
    g->Hint(GL_POINT_SMOOTH_HINT, GL_DONT_CARE);
    g->Hint(GL_LINE_SMOOTH_HINT, GL_DONT_CARE);
    g->Hint(GL_POLYGON_SMOOTH_HINT, GL_DONT_CARE);
}
