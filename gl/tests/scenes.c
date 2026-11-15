/*
 * scenes.c - see scenes.h. GL 1.1 references are to the specification's
 * sections ("2.6.1"); hardware facts the models rely on are cited from
 * docs/hw/3d.md.
 *
 * The model works in GL window coordinates: pixel (i, j) has its centre at
 * (i + 0.5, j + 0.5), row 0 is the lowest, and glReadPixels returns row 0
 * first. Nothing here knows how gl/ stores its buffers: the y flip, the
 * winding and the provoking vertex are only right if the pictures match.
 *
 * Colours: the flat colours come from a palette whose bytes (0, 32, 64,
 * 96, 128, 255) quantise to the same value in 5 and 6 bits whether the
 * ROP rounds 255 c and keeps the top bits (draws, docs/hw/3d.md "ROP") or
 * rounds c (2^b - 1) (clears); those pixels are judged exactly.
 * Interpolated colours are judged within 2 of 255, or one step and 2 of
 * 255 in a 5- or 6-bit channel.
 */
#include "scenes.h"
#include <stdarg.h>
#include <stddef.h>

#define MAXPX (GLS_MAX_W * GLS_MAX_H)
#define EDGE  0.05                      /* pixels this close to an edge are not judged */

static GLubyte got[MAXPX * 4], want[MAXPX * 4];
static unsigned char care[MAXPX];       /* 0: not judged, 1: exact, 2: interpolated */

/* ------------------------------------------------------------ text */

static void put(char *o, unsigned size, unsigned *n, char c)
{
    if (*n + 1 < size) o[(*n)++] = c;   /* truncates at size - 1 */
}

static void put_u(char *o, unsigned size, unsigned *n, unsigned v, unsigned base)
{
    char t[12];
    unsigned k = 0;
    do { t[k++] = "0123456789abcdef"[v % base]; v /= base; } while (v && k < sizeof t);
    while (k) put(o, size, n, t[--k]);
}

/* %d %u %x %s %c, no width */
static unsigned vfmt(char *o, unsigned size, const char *f, va_list ap)
{
    unsigned n = 0;
    for (; *f; f++) {
        if (*f != '%') { put(o, size, &n, *f); continue; }
        switch (*++f) {
        case 'd': { int v = va_arg(ap, int); if (v < 0) { put(o, size, &n, '-'); v = -v; } put_u(o, size, &n, (unsigned)v, 10); break; }
        case 'u': put_u(o, size, &n, va_arg(ap, unsigned), 10); break;
        case 'x': put_u(o, size, &n, va_arg(ap, unsigned), 16); break;
        case 'c': put(o, size, &n, (char)va_arg(ap, int)); break;
        case 's': { const char *s = va_arg(ap, const char *); while (s && *s) put(o, size, &n, *s++); break; }
        default: put(o, size, &n, *f); break;
        }
    }
    if (size) o[n < size ? n : size - 1] = 0;
    return n;
}

static char cur_name[64];               /* group/name of the scene that runs */

static void puts_(char *o, unsigned size, unsigned *n, const char *s)
{
    while (s && *s) put(o, size, n, *s++);
}

/* "ok   group/name what (config): message" or "FAIL ..." */
static void say(struct gls *e, int ok, const char *what, const char *fmt, ...)
{
    char line[400], msg[300];
    unsigned n = 0;
    va_list ap;
    va_start(ap, fmt);
    vfmt(msg, sizeof msg, fmt, ap);
    va_end(ap);
    puts_(line, sizeof line, &n, ok ? "ok   " : "FAIL ");
    puts_(line, sizeof line, &n, cur_name);
    if (what && *what) {
        put(line, sizeof line, &n, ' ');
        puts_(line, sizeof line, &n, what);
    }
    puts_(line, sizeof line, &n, " (");
    puts_(line, sizeof line, &n, e->config);
    put(line, sizeof line, &n, ')');
    if (msg[0]) {
        puts_(line, sizeof line, &n, ": ");
        puts_(line, sizeof line, &n, msg);
    }
    line[n < sizeof line ? n : sizeof line - 1] = 0;
    e->checks++;
    if (!ok) e->fails++;
    e->print(e->ctx, line);
}

static void note(struct gls *e, const char *fmt, ...)
{
    char line[400];
    unsigned n = 0;
    va_list ap;
    const char *pre = "info ", *s = cur_name;
    while (*pre) put(line, sizeof line, &n, *pre++);
    while (*s) put(line, sizeof line, &n, *s++);
    put(line, sizeof line, &n, ':');
    put(line, sizeof line, &n, ' ');
    va_start(ap, fmt);
    vfmt(line + n, sizeof line - n, fmt, ap);
    va_end(ap);
    e->print(e->ctx, line);
}

/* ------------------------------------------------------------ binding */

#define B(n) { "gl" #n, (unsigned)((char *)&((struct gls_gl *)0)->n - (char *)0) }
static const struct { const char *name; unsigned off; } names[] = {
    B(Begin), B(End), B(Vertex2f), B(Vertex3f), B(Vertex4f), B(Color4ub), B(Color4f), B(Color3f), B(Rectf),
    B(Enable), B(Disable), B(IsEnabled), B(ClearColor), B(ClearDepth), B(ClearStencil), B(Clear), B(Viewport),
    B(DepthRange), B(Scissor), B(ShadeModel), B(FrontFace), B(CullFace), B(PolygonMode), B(PolygonOffset),
    B(AlphaFunc), B(BlendFunc), B(DepthFunc), B(DepthMask), B(ColorMask), B(StencilFunc), B(StencilOp),
    B(StencilMask), B(LineWidth), B(PointSize), B(PixelStorei), B(ReadPixels), B(GetError), B(GetIntegerv),
    B(GetFloatv), B(GetString), B(MatrixMode), B(LoadIdentity), B(LoadMatrixf), B(MultMatrixf), B(PushMatrix),
    B(PopMatrix), B(Translatef), B(Rotatef), B(Scalef), B(Ortho), B(Frustum), B(Finish),
};
#undef B

int gls_bind(struct gls *e, gl_proc (*proc)(void *ctx, const char *name), void *ctx)
{
    unsigned i;
    int missing = 0;
    for (i = 0; i < sizeof names / sizeof names[0]; i++) {
        gl_proc f = proc(ctx, names[i].name);
        if (!f) missing++;
        *(gl_proc *)((char *)&e->gl + names[i].off) = f;
    }
    return missing;
}

/* ------------------------------------------------------------ the model */

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

/* the byte glReadPixels gives for a stored component: the n-bit value to
 * [0, 1], rounded to 8 bits (4.3.2) */
static int expand(int q, int bits)
{
    int max = (1 << bits) - 1;
    return (q * 255 * 2 + max) / (2 * max);
}

/* colour c of a draw stored in `bits` bits and read back as a byte: the
 * ROP rounds 255 c and keeps the top bits (docs/hw/3d.md); no channel
 * (alpha of R5G6B5) reads 1 */
static int qdraw(double c, int bits)
{
    int k = clampi((int)(c * 255.0 + 0.5), 0, 255);
    if (bits == 0) return 255;
    if (bits >= 8) return k;
    return expand(k >> (8 - bits), bits);
}

static int bits_of(const struct gls *e, int ch)
{
    return ch == 0 ? e->rbits : ch == 1 ? e->gbits : ch == 2 ? e->bbits : e->abits;
}

static void m_set(struct gls *e, int x, int y, const double c[4], int how)
{
    int i, k;
    if (x < 0 || y < 0 || x >= e->w || y >= e->h) return;
    i = y * e->w + x;
    care[i] = (unsigned char)how;
    for (k = 0; k < 4; k++) want[i * 4 + k] = (GLubyte)qdraw(c[k], bits_of(e, k));
}

static void m_dc(struct gls *e, int x, int y)
{
    if (x < 0 || y < 0 || x >= e->w || y >= e->h) return;
    care[y * e->w + x] = 0;
}

static void m_fill(struct gls *e, const double c[4])
{
    int x, y;
    for (y = 0; y < e->h; y++)
        for (x = 0; x < e->w; x++) m_set(e, x, y, c, 1);
}

/* a GL window-coordinate rectangle whose edges lie off the pixel centres:
 * the pixels with centres inside */
static void m_rect(struct gls *e, double x0, double y0, double x1, double y1, const double c[4])
{
    int x, y;
    for (y = 0; y < e->h; y++)
        for (x = 0; x < e->w; x++) {
            double cx = x + 0.5, cy = y + 0.5;
            double d = cx - x0;
            if (x1 - cx < d) d = x1 - cx;
            if (cy - y0 < d) d = cy - y0;
            if (y1 - cy < d) d = y1 - cy;
            if (d > EDGE) m_set(e, x, y, c, 1);
            else if (d > -EDGE) m_dc(e, x, y);
        }
}

/* a vertex in window coordinates with its colour and clip w */
struct mv { double x, y, z, w; double c[4]; };

/* a triangle (3.5.1): pixels whose centre is inside, colour flat (`flat`
 * not NULL) or interpolated perspective-correctly by the clip w's */
static void m_tri(struct gls *e, const struct mv *a, const struct mv *b, const struct mv *c, const double *flat)
{
    double area = (b->x - a->x) * (c->y - a->y) - (c->x - a->x) * (b->y - a->y);
    double la, lb, lc;
    int x, y, k;
    if (area == 0.0) return;
    la = (b->x - c->x) * (b->x - c->x) + (b->y - c->y) * (b->y - c->y);
    lb = (c->x - a->x) * (c->x - a->x) + (c->y - a->y) * (c->y - a->y);
    lc = (a->x - b->x) * (a->x - b->x) + (a->y - b->y) * (a->y - b->y);
    {   /* square roots without libm: Newton */
        double *l[3];
        int i, n;
        l[0] = &la; l[1] = &lb; l[2] = &lc;
        for (i = 0; i < 3; i++) {
            double v = *l[i], s = v > 1 ? v : 1;
            for (n = 0; n < 60; n++) s = 0.5 * (s + v / s);
            *l[i] = s;
        }
    }
    for (y = 0; y < e->h; y++)
        for (x = 0; x < e->w; x++) {
            double px = x + 0.5, py = y + 0.5;
            /* signed areas of the sub-triangles, positive inside */
            double wa = ((b->x - px) * (c->y - py) - (c->x - px) * (b->y - py)) / area;
            double wb = ((c->x - px) * (a->y - py) - (a->x - px) * (c->y - py)) / area;
            double wc = 1.0 - wa - wb;
            /* distances in pixels: barycentric * twice the area / the opposite edge */
            double da = wa * (area < 0 ? -area : area) / la, db = wb * (area < 0 ? -area : area) / lb;
            double dc = wc * (area < 0 ? -area : area) / lc, d = da;
            if (db < d) d = db;
            if (dc < d) d = dc;
            if (d > EDGE) {
                double col[4];
                if (flat) {
                    for (k = 0; k < 4; k++) col[k] = flat[k];
                    m_set(e, x, y, col, 1);
                } else {
                    double ia = wa / a->w, ib = wb / b->w, ic = wc / c->w, s = ia + ib + ic;
                    for (k = 0; k < 4; k++) col[k] = (ia * a->c[k] + ib * b->c[k] + ic * c->c[k]) / s;
                    m_set(e, x, y, col, 2);
                }
            } else if (d > -EDGE) {
                m_dc(e, x, y);
            }
        }
}

/* GL window coordinates of object vertex v under mvp (column-major) and
 * viewport vp (2.10) */
static void project(const double *mvp, const double *vp, const double *v, struct mv *o)
{
    double cl[4];
    int r;
    for (r = 0; r < 4; r++) cl[r] = mvp[r] * v[0] + mvp[4 + r] * v[1] + mvp[8 + r] * v[2] + mvp[12 + r] * v[3];
    o->w = cl[3];
    o->x = vp[0] + (cl[0] / cl[3] + 1.0) * vp[2] * 0.5;
    o->y = vp[1] + (cl[1] / cl[3] + 1.0) * vp[3] * 0.5;
    o->z = cl[2] / cl[3];
}

static void mat_mul(double *r, const double *a, const double *b)
{
    double t[16];
    int i, j, k;
    for (j = 0; j < 4; j++)
        for (i = 0; i < 4; i++) {
            double s = 0;
            for (k = 0; k < 4; k++) s += a[k * 4 + i] * b[j * 4 + k];
            t[j * 4 + i] = s;
        }
    for (i = 0; i < 16; i++) r[i] = t[i];
}

static void mat_id(double *m)
{
    int i;
    for (i = 0; i < 16; i++) m[i] = (i % 5) == 0 ? 1.0 : 0.0;
}

/* glOrtho's matrix (2.10.2) */
static void mat_ortho(double *m, double l, double r, double b, double t, double n, double f)
{
    mat_id(m);
    m[0] = 2 / (r - l);
    m[5] = 2 / (t - b);
    m[10] = -2 / (f - n);
    m[12] = -(r + l) / (r - l);
    m[13] = -(t + b) / (t - b);
    m[14] = -(f + n) / (f - n);
}

/* "x,y=RRGGBBAA/RRGGBBAA" of pixel i */
static void describe(char *o, unsigned size, int x, int y, int i)
{
    static const char hex[] = "0123456789abcdef";
    unsigned n = 0;
    int k;
    put_u(o, size, &n, (unsigned)x, 10);
    put(o, size, &n, ',');
    put_u(o, size, &n, (unsigned)y, 10);
    put(o, size, &n, '=');
    for (k = 0; k < 8; k++) {
        GLubyte v = k < 4 ? got[i * 4 + k] : want[i * 4 + k - 4];
        if (k == 4) put(o, size, &n, '/');
        put(o, size, &n, hex[v >> 4]);
        put(o, size, &n, hex[v & 15]);
    }
    o[n < size ? n : size - 1] = 0;
}

/* is pixel i what the model says (within its tolerance) */
static int pixel_ok(const struct gls *e, int i)
{
    int k;
    for (k = 0; k < 4; k++) {
        int d = (int)got[i * 4 + k] - (int)want[i * 4 + k], b = bits_of(e, k);
        int t = care[i] == 2 ? (b && b < 8 ? 255 / ((1 << b) - 1) + 2 : 2) : 0;
        if (d < -t || d > t) return 0;
    }
    return 1;
}

static void read_all(struct gls *e)
{
    int k;
    for (k = 0; k < e->w * e->h * 4; k++) got[k] = 0xcd;
    e->gl.PixelStorei(GL_PACK_ALIGNMENT, 4);
    e->gl.ReadPixels(0, 0, e->w, e->h, GL_RGBA, GL_UNSIGNED_BYTE, got);
}

/* read back the whole drawable and compare with the model */
static int check(struct gls *e, const char *what)
{
    int x, y, judged = 0, wrong = 0;
    char first[3][48];
    first[0][0] = first[1][0] = first[2][0] = 0;
    read_all(e);
    for (y = 0; y < e->h; y++)
        for (x = 0; x < e->w; x++) {
            int i = y * e->w + x;
            if (!care[i]) continue;
            judged++;
            if (pixel_ok(e, i)) continue;
            if (wrong < 3) describe(first[wrong], sizeof first[0], x, y, i);
            wrong++;
        }
    if (!wrong) {
        say(e, 1, what, "%d pixels judged", judged);
        return 1;
    }
    say(e, 0, what, "%d of %d pixels wrong (x,y=got/want RGBA): %s %s %s", wrong, judged, first[0], first[1], first[2]);
    /* a map of the lowest rows, row 0 last as on the screen: . right, X wrong, blank not judged */
    if (e->w <= 96) {
        int top = e->h > 24 ? 24 : e->h;
        for (y = top - 1; y >= 0; y--) {
            char row[GLS_MAX_W + 1];
            for (x = 0; x < e->w; x++) {
                int i = y * e->w + x;
                row[x] = !care[i] ? ' ' : pixel_ok(e, i) ? '.' : 'X';
            }
            row[e->w] = 0;
            note(e, "  %s", row);
        }
    }
    return 0;
}

/* the GL error must be `want` (and is cleared) */
static void expect_error(struct gls *e, GLenum wanted, const char *what)
{
    GLenum err = e->gl.GetError();
    while (e->gl.GetError() != GL_NO_ERROR) { }
    say(e, err == wanted, what, "glGetError %x, want %x", err, wanted);
}

/* ------------------------------------------------------------ state */

/* GL's initial state as far as the scenes use it, an orthographic
 * projection with window coordinates as object coordinates, and dithering
 * off (scenes that judge exact colours; basic/dither turns it on) */
static void reset(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    g->Viewport(0, 0, e->w, e->h);
    g->DepthRange(0.0, 1.0);
    g->Scissor(0, 0, e->w, e->h);
    g->MatrixMode(GL_PROJECTION);
    g->LoadIdentity();
    g->Ortho(0.0, e->w, 0.0, e->h, -1.0, 1.0);
    g->MatrixMode(GL_MODELVIEW);
    g->LoadIdentity();
    g->Disable(GL_SCISSOR_TEST);
    g->Disable(GL_CULL_FACE);
    g->Disable(GL_DEPTH_TEST);
    g->Disable(GL_STENCIL_TEST);
    g->Disable(GL_ALPHA_TEST);
    g->Disable(GL_BLEND);
    g->Disable(GL_POLYGON_OFFSET_FILL);
    g->Disable(GL_DITHER);
    g->ShadeModel(GL_SMOOTH);
    g->FrontFace(GL_CCW);
    g->CullFace(GL_BACK);
    g->PolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    g->PolygonOffset(0.0f, 0.0f);
    g->DepthFunc(GL_LESS);
    g->DepthMask(GL_TRUE);
    g->ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    g->StencilFunc(GL_ALWAYS, 0, ~0u);
    g->StencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    g->StencilMask(~0u);
    g->AlphaFunc(GL_ALWAYS, 0.0f);
    g->BlendFunc(GL_ONE, GL_ZERO);
    g->ClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    g->ClearDepth(1.0);
    g->ClearStencil(0);
    g->Color4ub(255, 255, 255, 255);
    g->PixelStorei(GL_PACK_ALIGNMENT, 4);
    while (g->GetError() != GL_NO_ERROR) { }
}

/* the palette (see the top): k * 32 for k < 5, and 255 */
static const unsigned char pal[6] = { 0, 32, 64, 96, 128, 255 };

static void colour_of(int i, double c[4], GLubyte b[4])
{
    /* i -> a distinct RGB of the palette, opaque */
    int r = pal[(i * 5 + 1) % 6], gg = pal[(i * 2 + 3) % 6], bb = pal[(i + 4) % 6];
    if (r == gg && gg == bb) bb = pal[(i + 5) % 6];
    b[0] = (GLubyte)r; b[1] = (GLubyte)gg; b[2] = (GLubyte)bb; b[3] = 255;
    c[0] = r / 255.0; c[1] = gg / 255.0; c[2] = bb / 255.0; c[3] = 1.0;
}

static void clear_to(struct gls *e, int r, int g, int b, int a)
{
    double c[4];
    c[0] = r / 255.0; c[1] = g / 255.0; c[2] = b / 255.0; c[3] = a / 255.0;
    e->gl.ClearColor((GLfloat)c[0], (GLfloat)c[1], (GLfloat)c[2], (GLfloat)c[3]);
    e->gl.Clear(GL_COLOR_BUFFER_BIT);
    m_fill(e, c);
}

/* ------------------------------------------------------------ helpers for drawing */

static void vtx(struct gls *e, double x, double y)
{
    e->gl.Vertex2f((GLfloat)x, (GLfloat)y);
}

static void col(struct gls *e, const GLubyte b[4])
{
    e->gl.Color4ub(b[0], b[1], b[2], b[3]);
}

/* a model vertex at GL window position (x, y) with colour c (w = 1: the
 * scenes' orthographic projection maps object to window coordinates) */
static struct mv wv(double x, double y, const double *c)
{
    struct mv v;
    int k;
    v.x = x;
    v.y = y;
    v.z = 0;
    v.w = 1;
    for (k = 0; k < 4; k++) v.c[k] = c ? c[k] : 1.0;
    return v;
}

/* the triangles a polygon primitive is made of, each with its vertices in
 * the order that decides its facing (2.6.1, 2.13.1: every second triangle
 * of a strip reversed) and GL's provoking vertex (table 2.2) */
static unsigned decompose(GLenum prim, unsigned n, unsigned tri[][3], unsigned *prov)
{
    unsigned k, t = 0;
    switch (prim) {
    case GL_TRIANGLES:
        for (k = 0; k + 2 < n; k += 3, t++) { tri[t][0] = k; tri[t][1] = k + 1; tri[t][2] = k + 2; prov[t] = k + 2; }
        break;
    case GL_TRIANGLE_STRIP:
        for (k = 0; k + 2 < n; k++, t++) {
            tri[t][0] = (k & 1) ? k + 1 : k;
            tri[t][1] = (k & 1) ? k : k + 1;
            tri[t][2] = k + 2;
            prov[t] = k + 2;
        }
        break;
    case GL_TRIANGLE_FAN:
        for (k = 1; k + 1 < n; k++, t++) { tri[t][0] = 0; tri[t][1] = k; tri[t][2] = k + 1; prov[t] = k + 1; }
        break;
    case GL_QUADS:
        for (k = 0; k + 3 < n; k += 4) {
            tri[t][0] = k; tri[t][1] = k + 1; tri[t][2] = k + 2; prov[t++] = k + 3;
            tri[t][0] = k; tri[t][1] = k + 2; tri[t][2] = k + 3; prov[t++] = k + 3;
        }
        break;
    case GL_QUAD_STRIP:                 /* quad k: vertices 2k, 2k+1, 2k+3, 2k+2 around; provoking 2k+3 */
        for (k = 0; 2 * k + 3 < n; k++) {
            tri[t][0] = 2 * k; tri[t][1] = 2 * k + 1; tri[t][2] = 2 * k + 3; prov[t++] = 2 * k + 3;
            tri[t][0] = 2 * k; tri[t][1] = 2 * k + 3; tri[t][2] = 2 * k + 2; prov[t++] = 2 * k + 3;
        }
        break;
    case GL_POLYGON:                    /* provoking: the first vertex */
        for (k = 1; k + 1 < n; k++, t++) { tri[t][0] = 0; tri[t][1] = k; tri[t][2] = k + 1; prov[t] = 0; }
        break;
    }
    return t;
}

static const char *prim_name(GLenum p)
{
    static const char *const n[10] = { "POINTS", "LINES", "LINE_LOOP", "LINE_STRIP", "TRIANGLES", "TRIANGLE_STRIP",
                                       "TRIANGLE_FAN", "QUADS", "QUAD_STRIP", "POLYGON" };
    return p < 10 ? n[p] : "?";
}

/* the six polygon primitives, each in a cell of the drawable: vertices in
 * cell coordinates (a 20 x 16 cell; off the pixel grid) */
struct pshape { GLenum prim; unsigned n; double v[10][2]; };
static const struct pshape shapes[6] = {
    { GL_TRIANGLES, 6, { { 1.2, 1.3 }, { 9.7, 2.1 }, { 4.1, 13.6 }, { 11.3, 3.2 }, { 18.6, 1.4 }, { 17.2, 14.7 } } },
    { GL_TRIANGLE_STRIP, 6, { { 1.3, 1.2 }, { 1.7, 14.6 }, { 7.2, 2.3 }, { 8.1, 13.4 }, { 18.4, 1.7 }, { 17.6, 14.3 } } },
    { GL_TRIANGLE_FAN, 6, { { 10.2, 8.3 }, { 1.4, 1.6 }, { 18.7, 1.2 }, { 18.3, 14.6 }, { 9.6, 15.2 }, { 1.2, 13.7 } } },
    { GL_QUADS, 8, { { 1.2, 1.4 }, { 8.6, 1.3 }, { 8.3, 14.2 }, { 1.6, 13.7 }, { 10.7, 3.3 }, { 18.6, 1.2 },
                     { 17.4, 14.6 }, { 11.3, 12.2 } } },
    { GL_QUAD_STRIP, 8, { { 1.3, 1.2 }, { 1.6, 14.7 }, { 6.4, 2.3 }, { 7.1, 13.6 }, { 12.6, 1.6 }, { 13.2, 14.4 },
                          { 18.7, 2.4 }, { 18.2, 13.3 } } },
    { GL_POLYGON, 5, { { 3.2, 1.3 }, { 16.6, 1.7 }, { 18.7, 9.4 }, { 10.4, 15.3 }, { 1.3, 10.2 } } },
};

/* the origin of cell k of a grid of 20 x 16 cells, from the lower left */
static void cell(const struct gls *e, unsigned k, double *x, double *y)
{
    unsigned per = (unsigned)e->w / 20;
    if (!per) per = 1;
    *x = (k % per) * 20.0;
    *y = (k / per) * 16.0;
}

/* ------------------------------------------------------------ basic */

static void s_clear(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    double c[4];
    clear_to(e, 32, 64, 128, 255);
    check(e, "colour");
    clear_to(e, 255, 0, 96, 32);
    check(e, "second colour");
    /* the colour mask on a clear (4.2.3): red and blue only */
    g->ColorMask(GL_TRUE, GL_FALSE, GL_TRUE, GL_FALSE);
    g->ClearColor(64 / 255.0f, 1.0f, 128 / 255.0f, 0.0f);
    g->Clear(GL_COLOR_BUFFER_BIT);
    g->ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    c[0] = 64 / 255.0; c[1] = 0.0; c[2] = 128 / 255.0; c[3] = 32 / 255.0;
    m_fill(e, c);
    check(e, "colour mask red, blue");
}

static void s_clear_scissor(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    double c[4];
    clear_to(e, 0, 0, 0, 255);
    g->Enable(GL_SCISSOR_TEST);
    g->Scissor(5, 3, 20, 10);
    g->ClearColor(1.0f, 128 / 255.0f, 0.0f, 1.0f);
    g->Clear(GL_COLOR_BUFFER_BIT);
    c[0] = 1.0; c[1] = 128 / 255.0; c[2] = 0.0; c[3] = 1.0;
    m_rect(e, 5, 3, 25, 13, c);
    check(e, "box 5,3 20x10");
    /* a box over the top left corner, partly outside */
    g->Scissor(-4, e->h - 6, 12, 40);
    g->ClearColor(0.0f, 1.0f, 1.0f, 1.0f);
    g->Clear(GL_COLOR_BUFFER_BIT);
    c[0] = 0.0; c[1] = 1.0; c[2] = 1.0;
    m_rect(e, -4, e->h - 6, 8, e->h + 34, c);
    check(e, "box over the top left corner");
    g->Scissor(9, 9, 0, 5);             /* empty: clears nothing */
    g->ClearColor(1.0f, 1.0f, 1.0f, 1.0f);
    g->Clear(GL_COLOR_BUFFER_BIT);
    check(e, "empty box");
}

static void s_viewport(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    double c[4];
    GLint vp[4];
    clear_to(e, 0, 0, 64, 255);
    g->MatrixMode(GL_PROJECTION);
    g->LoadIdentity();
    g->MatrixMode(GL_MODELVIEW);
    g->Viewport(7, 5, 30, 20);
    g->Color4ub(255, 255, 0, 255);
    g->Rectf(-1.0f, -1.0f, 1.0f, 1.0f);  /* NDC's whole square: the viewport exactly */
    c[0] = 1.0; c[1] = 1.0; c[2] = 0.0; c[3] = 1.0;
    m_rect(e, 7, 5, 37, 25, c);
    check(e, "7,5 30x20");
    g->Viewport(-10, e->h - 12, 30, 20);
    g->Color4ub(0, 255, 128, 255);
    g->Rectf(-1.0f, -1.0f, 1.0f, 1.0f);
    c[0] = 0.0; c[1] = 1.0; c[2] = 128 / 255.0;
    m_rect(e, -10, e->h - 12, 20, e->h + 8, c);
    check(e, "over the top left corner");
    g->Viewport(0, 0, e->w, e->h);
    g->Color4ub(255, 0, 255, 255);
    g->Rectf(-0.5f, -0.5f, 0.5f, 0.5f);
    c[0] = 1.0; c[1] = 0.0; c[2] = 1.0;
    m_rect(e, e->w * 0.25, e->h * 0.25, e->w * 0.75, e->h * 0.75, c);
    check(e, "the middle half");
    g->Viewport(3, 4, 50, 40);
    g->GetIntegerv(GL_VIEWPORT, vp);
    say(e, vp[0] == 3 && vp[1] == 4 && vp[2] == 50 && vp[3] == 40, "GL_VIEWPORT", "%d %d %d %d", vp[0], vp[1], vp[2], vp[3]);
}

static void s_scissor(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    double c[4];
    clear_to(e, 64, 0, 0, 255);
    g->Enable(GL_SCISSOR_TEST);
    g->Scissor(10, 8, 17, 11);
    g->Color4ub(0, 128, 255, 255);
    g->Rectf(0.0f, 0.0f, (GLfloat)e->w, (GLfloat)e->h);
    c[0] = 0.0; c[1] = 128 / 255.0; c[2] = 1.0; c[3] = 1.0;
    m_rect(e, 10, 8, 27, 19, c);
    check(e, "box 10,8 17x11");
    g->Scissor(0, 0, 0, 0);
    g->Color4ub(255, 255, 255, 255);
    g->Rectf(0.0f, 0.0f, (GLfloat)e->w, (GLfloat)e->h);
    check(e, "empty box");
    g->Disable(GL_SCISSOR_TEST);
    g->Scissor(1, 1, 2, 2);             /* off: no effect */
    g->Color4ub(0, 64, 0, 255);
    g->Rectf(0.0f, 0.0f, (GLfloat)e->w, (GLfloat)e->h);
    c[0] = 0.0; c[1] = 64 / 255.0; c[2] = 0.0;
    m_fill(e, c);
    check(e, "test off");
}

static void s_points(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const int pts[8][2] = { { 0, 0 }, { 5, 3 }, { 17, 9 }, { 30, 1 }, { 2, 20 }, { 44, 30 }, { 1, 2 }, { 0, 40 } };
    GLfloat range[2] = { 0, 0 };
    double c[4];
    GLubyte b[4];
    int i;
    clear_to(e, 0, 0, 0, 255);
    g->Begin(GL_POINTS);
    for (i = 0; i < 8; i++) {
        if (pts[i][0] >= e->w || pts[i][1] >= e->h) continue;
        colour_of(i + 1, c, b);
        col(e, b);
        vtx(e, pts[i][0] + 0.5, pts[i][1] + 0.5);
        m_set(e, pts[i][0], pts[i][1], c, 1);
    }
    g->End();
    /* the top right corner pixel */
    g->Begin(GL_POINTS);
    colour_of(3, c, b);
    col(e, b);
    vtx(e, e->w - 0.5, e->h - 0.5);
    g->End();
    m_set(e, e->w - 1, e->h - 1, c, 1);
    check(e, "at pixel centres");
    g->GetFloatv(GL_POINT_SIZE_RANGE, range);
    say(e, range[0] == 1.0f && range[1] == 1.0f, "GL_POINT_SIZE_RANGE", "%d..%d", (int)range[0], (int)range[1]);
    /* sizes are clamped to the range (3.3) */
    g->PointSize(4.0f);
    g->Begin(GL_POINTS);
    colour_of(4, c, b);
    col(e, b);
    vtx(e, 25.5, 20.5);
    g->End();
    g->PointSize(1.0f);
    m_set(e, 25, 20, c, 1);
    check(e, "size 4 clamped to 1");
}

/* a segment by the diamond-exit rule (3.4.1) for end points inside their
 * pixels' diamonds (the scenes' lines): the first pixel is drawn, the last
 * is not, and every column (row, for a y-major line) between has the
 * pixel at the line's height at the column's centre. Pixels the line
 * passes within EDGE of a pixel boundary are not judged. */
static void m_line(struct gls *e, double x0, double y0, double x1, double y1, const double *c)
{
    double dx = x1 - x0, dy = y1 - y0;
    int xmajor = (dx < 0 ? -dx : dx) >= (dy < 0 ? -dy : dy);
    int i0 = (int)(xmajor ? x0 : y0), i1 = (int)(xmajor ? x1 : y1), step = i1 >= i0 ? 1 : -1, i;
    for (i = i0; i != i1; i += step) {
        double o, f;
        int j;
        if (i == i0) {                  /* the start pixel */
            if (xmajor) m_set(e, i, (int)y0, c, 1);
            else m_set(e, (int)x0, i, c, 1);
            continue;
        }
        if (xmajor) o = y0 + (i + 0.5 - x0) / dx * dy;
        else o = x0 + (i + 0.5 - y0) / dy * dx;
        j = (int)o;
        f = o - j;
        if (f < EDGE || f > 1 - EDGE) {
            if (xmajor) { m_dc(e, i, j); m_dc(e, i, j - 1); }
            else { m_dc(e, j, i); m_dc(e, j - 1, i); }
            continue;
        }
        if (xmajor) m_set(e, i, j, c, 1);
        else m_set(e, j, i, c, 1);
    }
}

static void s_lines(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLfloat range[2] = { 0, 0 };
    double c[4];
    GLubyte b[4];
    clear_to(e, 0, 0, 0, 255);
    /* GL_LINES: a horizontal, a vertical and a shallow one */
    g->Begin(GL_LINES);
    colour_of(1, c, b); col(e, b);
    vtx(e, 4.5, 10.5); vtx(e, 20.5, 10.5);
    m_line(e, 4.5, 10.5, 20.5, 10.5, c);
    colour_of(2, c, b); col(e, b);
    vtx(e, 30.5, 4.5); vtx(e, 30.5, 30.5);
    m_line(e, 30.5, 4.5, 30.5, 30.5, c);
    colour_of(3, c, b); col(e, b);
    vtx(e, 34.5, 2.7); vtx(e, 58.5, 10.3);
    m_line(e, 34.5, 2.7, 58.5, 10.3, c);
    g->End();
    check(e, "GL_LINES");
    clear_to(e, 0, 0, 0, 255);
    g->Begin(GL_LINE_STRIP);            /* an L: down, then right */
    colour_of(4, c, b); col(e, b);
    vtx(e, 3.5, 30.5); vtx(e, 3.5, 5.5); vtx(e, 25.5, 5.5);
    g->End();
    m_line(e, 3.5, 30.5, 3.5, 5.5, c);
    m_line(e, 3.5, 5.5, 25.5, 5.5, c);
    g->Begin(GL_LINE_LOOP);             /* a rectangle */
    colour_of(5, c, b); col(e, b);
    vtx(e, 32.5, 4.5); vtx(e, 50.5, 4.5); vtx(e, 50.5, 20.5); vtx(e, 32.5, 20.5);
    g->End();
    m_line(e, 32.5, 4.5, 50.5, 4.5, c);
    m_line(e, 50.5, 4.5, 50.5, 20.5, c);
    m_line(e, 50.5, 20.5, 32.5, 20.5, c);
    m_line(e, 32.5, 20.5, 32.5, 4.5, c);
    check(e, "GL_LINE_STRIP, GL_LINE_LOOP");
    g->GetFloatv(GL_LINE_WIDTH_RANGE, range);
    say(e, range[0] == 1.0f && range[1] == 1.0f, "GL_LINE_WIDTH_RANGE", "%d..%d", (int)range[0], (int)range[1]);
    g->LineWidth(3.0f);                 /* clamped to the range (3.4.2) */
    g->Begin(GL_LINES);
    colour_of(6, c, b); col(e, b);
    vtx(e, 8.5, 40.5); vtx(e, 40.5, 40.5);
    g->End();
    g->LineWidth(1.0f);
    if (e->h > 42) m_line(e, 8.5, 40.5, 40.5, 40.5, c);
    check(e, "width 3 clamped to 1");
}

/* each polygon primitive in its cell, one colour each (coverage) */
static void s_polygons(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    unsigned s, k, t, nt, tri[16][3], prov[16];
    char what[48];
    for (s = 0; s < 6; s++) {
        const struct pshape *p = &shapes[s];
        double ox, oy, c[4];
        GLubyte b[4];
        struct mv v[10];
        clear_to(e, 0, 0, 0, 255);
        cell(e, s, &ox, &oy);
        colour_of(s + 2, c, b);
        col(e, b);
        g->Begin(p->prim);
        for (k = 0; k < p->n; k++) {
            vtx(e, ox + p->v[k][0], oy + p->v[k][1]);
            v[k] = wv(ox + p->v[k][0], oy + p->v[k][1], c);
        }
        g->End();
        nt = decompose(p->prim, p->n, tri, prov);
        for (t = 0; t < nt; t++) m_tri(e, &v[tri[t][0]], &v[tri[t][1]], &v[tri[t][2]], c);
        {
            unsigned n = 0;
            const char *nm = prim_name(p->prim);
            while (*nm && n < sizeof what - 1) what[n++] = *nm++;
            what[n] = 0;
        }
        check(e, what);
    }
}

static void s_smooth(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const double cs[3][4] = { { 1, 0, 0, 1 }, { 0, 1, 0, 1 }, { 0, 0, 1, 1 } };
    struct mv a, b, c;
    clear_to(e, 0, 0, 0, 255);
    a = wv(2.3, 1.7, cs[0]);
    b = wv(e->w - 3.4, 6.2, cs[1]);
    c = wv(e->w * 0.4 + 0.3, e->h - 2.6, cs[2]);
    g->Begin(GL_TRIANGLES);
    g->Color4f(1, 0, 0, 1); vtx(e, a.x, a.y);
    g->Color4f(0, 1, 0, 1); vtx(e, b.x, b.y);
    g->Color4f(0, 0, 1, 1); vtx(e, c.x, c.y);
    g->End();
    m_tri(e, &a, &b, &c, NULL);
    check(e, "interpolated colours");
}

/* flat shading (2.13.7): every primitive takes the colour of GL's
 * provoking vertex (table 2.2): the last vertex of each line, triangle and
 * quad, the first of a polygon */
static void s_flat(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    unsigned s, k, t, nt, tri[16][3], prov[16];
    char what[48];
    g->ShadeModel(GL_FLAT);
    for (s = 0; s < 6; s++) {
        const struct pshape *p = &shapes[s];
        double ox, oy, c[10][4];
        GLubyte b[10][4];
        struct mv v[10];
        clear_to(e, 0, 0, 0, 255);
        cell(e, s, &ox, &oy);
        g->Begin(p->prim);
        for (k = 0; k < p->n; k++) {
            colour_of(k + 1, c[k], b[k]);
            col(e, b[k]);
            vtx(e, ox + p->v[k][0], oy + p->v[k][1]);
            v[k] = wv(ox + p->v[k][0], oy + p->v[k][1], c[k]);
        }
        g->End();
        nt = decompose(p->prim, p->n, tri, prov);
        for (t = 0; t < nt; t++) m_tri(e, &v[tri[t][0]], &v[tri[t][1]], &v[tri[t][2]], c[prov[t]]);
        {
            unsigned n = 0;
            const char *nm = prim_name(p->prim);
            while (*nm && n < sizeof what - 1) what[n++] = *nm++;
            what[n] = 0;
        }
        check(e, what);
    }
    /* lines: LINES 2i, LINE_STRIP i+1, LINE_LOOP i+1 and vertex 1 for the closing one */
    {
        double c[5][4];
        GLubyte b[5][4];
        static const double lv[4][2] = { { 6.5, 4.5 }, { 40.5, 4.5 }, { 40.5, 30.5 }, { 6.5, 30.5 } };
        for (k = 0; k < 5; k++) colour_of(k + 1, c[k], b[k]);
        clear_to(e, 0, 0, 0, 255);
        g->Begin(GL_LINES);
        col(e, b[0]); vtx(e, lv[0][0], lv[0][1]);
        col(e, b[1]); vtx(e, lv[1][0], lv[1][1]);
        col(e, b[2]); vtx(e, lv[2][0], lv[2][1]);
        col(e, b[3]); vtx(e, lv[3][0], lv[3][1]);
        g->End();
        m_line(e, lv[0][0], lv[0][1], lv[1][0], lv[1][1], c[1]);
        m_line(e, lv[2][0], lv[2][1], lv[3][0], lv[3][1], c[3]);
        check(e, "LINES");
        clear_to(e, 0, 0, 0, 255);
        g->Begin(GL_LINE_STRIP);
        for (k = 0; k < 4; k++) { col(e, b[k]); vtx(e, lv[k][0], lv[k][1]); }
        g->End();
        for (k = 0; k < 3; k++) m_line(e, lv[k][0], lv[k][1], lv[k + 1][0], lv[k + 1][1], c[k + 1]);
        check(e, "LINE_STRIP");
        clear_to(e, 0, 0, 0, 255);
        g->Begin(GL_LINE_LOOP);
        for (k = 0; k < 4; k++) { col(e, b[k]); vtx(e, lv[k][0], lv[k][1]); }
        g->End();
        for (k = 0; k < 3; k++) m_line(e, lv[k][0], lv[k][1], lv[k + 1][0], lv[k + 1][1], c[k + 1]);
        m_line(e, lv[3][0], lv[3][1], lv[0][0], lv[0][1], c[0]);
        check(e, "LINE_LOOP");
    }
}

/* the facing of a triangle by its window-coordinate area (2.13.1) */
static int is_front(const struct mv *a, const struct mv *b, const struct mv *c, GLenum front_face)
{
    double area = (b->x - a->x) * (c->y - a->y) - (c->x - a->x) * (b->y - a->y);
    return (area > 0) == (front_face == GL_CCW);
}

static int culled(int front, GLenum mode)
{
    return mode == GL_FRONT_AND_BACK || (mode == GL_FRONT && front) || (mode == GL_BACK && !front);
}

/* culling after the y flip: a counter-clockwise and a clockwise triangle
 * (in GL's window coordinates) under each front face and cull mode, then
 * the same under a projection that turns y over, then the polygon
 * primitives drawn counter-clockwise */
static void s_cull(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLenum faces[2] = { GL_CCW, GL_CW }, modes[3] = { GL_BACK, GL_FRONT, GL_FRONT_AND_BACK };
    static const char *const fn[2] = { "CCW", "CW" }, *const mn[3] = { "BACK", "FRONT", "FRONT_AND_BACK" };
    unsigned f, m, flip;
    char what[64];
    g->Enable(GL_CULL_FACE);
    for (flip = 0; flip < 2; flip++)
        for (f = 0; f < 2; f++)
            for (m = 0; m < 3; m++) {
                double c0[4], c1[4];
                GLubyte b0[4], b1[4];
                struct mv ccw[3], cw[3];
                /* object coordinates; under `flip` window y = h - object y */
                static const double tccw[3][2] = { { 3.3, 3.2 }, { 20.6, 4.1 }, { 9.7, 18.6 } };
                static const double tcw[3][2] = { { 26.3, 3.4 }, { 33.2, 18.7 }, { 45.6, 4.2 } };
                unsigned k;
                clear_to(e, 0, 0, 0, 255);
                g->MatrixMode(GL_PROJECTION);
                g->LoadIdentity();
                if (flip) g->Ortho(0.0, e->w, e->h, 0.0, -1.0, 1.0);
                else g->Ortho(0.0, e->w, 0.0, e->h, -1.0, 1.0);
                g->MatrixMode(GL_MODELVIEW);
                g->FrontFace(faces[f]);
                g->CullFace(modes[m]);
                colour_of(2, c0, b0);
                colour_of(5, c1, b1);
                g->Begin(GL_TRIANGLES);
                col(e, b0);
                for (k = 0; k < 3; k++) {
                    vtx(e, tccw[k][0], tccw[k][1]);
                    ccw[k] = wv(tccw[k][0], flip ? e->h - tccw[k][1] : tccw[k][1], c0);
                }
                col(e, b1);
                for (k = 0; k < 3; k++) {
                    vtx(e, tcw[k][0], tcw[k][1]);
                    cw[k] = wv(tcw[k][0], flip ? e->h - tcw[k][1] : tcw[k][1], c1);
                }
                g->End();
                if (!culled(is_front(&ccw[0], &ccw[1], &ccw[2], faces[f]), modes[m])) m_tri(e, &ccw[0], &ccw[1], &ccw[2], c0);
                if (!culled(is_front(&cw[0], &cw[1], &cw[2], faces[f]), modes[m])) m_tri(e, &cw[0], &cw[1], &cw[2], c1);
                {
                    unsigned n = 0;
                    const char *parts[4];
                    unsigned q;
                    parts[0] = fn[f]; parts[1] = " cull "; parts[2] = mn[m]; parts[3] = flip ? " y turned over" : "";
                    for (q = 0; q < 4; q++) {
                        const char *s = parts[q];
                        while (*s && n < sizeof what - 1) what[n++] = *s++;
                    }
                    what[n] = 0;
                }
                check(e, what);
            }
    reset(e);
    g->Enable(GL_CULL_FACE);
    for (m = 0; m < 2; m++) {           /* the polygon primitives as drawn (counter-clockwise): BACK keeps, FRONT culls */
        unsigned s, k, t, nt, tri[16][3], prov[16];
        clear_to(e, 0, 0, 0, 255);
        g->CullFace(modes[m]);
        for (s = 0; s < 6; s++) {
            const struct pshape *p = &shapes[s];
            double ox, oy, c[4];
            GLubyte b[4];
            struct mv v[10];
            cell(e, s, &ox, &oy);
            if (oy + 16 > e->h) continue;
            colour_of(s + 1, c, b);
            col(e, b);
            g->Begin(p->prim);
            for (k = 0; k < p->n; k++) {
                vtx(e, ox + p->v[k][0], oy + p->v[k][1]);
                v[k] = wv(ox + p->v[k][0], oy + p->v[k][1], c);
            }
            g->End();
            nt = decompose(p->prim, p->n, tri, prov);
            for (t = 0; t < nt; t++)
                if (!culled(is_front(&v[tri[t][0]], &v[tri[t][1]], &v[tri[t][2]], GL_CCW), modes[m]))
                    m_tri(e, &v[tri[t][0]], &v[tri[t][1]], &v[tri[t][2]], c);
        }
        check(e, m ? "the polygon primitives, cull FRONT" : "the polygon primitives, cull BACK");
    }
}

/* a rectangle whose edges lie close to pixel centres: exactly the pixels
 * whose centres are inside, judged at every pixel */
static void m_rect_exact(struct gls *e, double x0, double y0, double x1, double y1, const double c[4])
{
    int x, y;
    for (y = 0; y < e->h; y++)
        for (x = 0; x < e->w; x++)
            if (x + 0.5 > x0 && x + 0.5 < x1 && y + 0.5 > y0 && y + 0.5 < y1) m_set(e, x, y, c, 1);
}

/* pixel centres after the y flip: edges 1/100 of a pixel on either side
 * of a centre decide the column and the row; row 0 is the lowest and comes
 * first out of glReadPixels */
static void s_centres(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    double c[4];
    GLubyte b[4], px[4];
    GLint sub = 0;
    clear_to(e, 0, 0, 0, 255);
    colour_of(1, c, b);
    col(e, b);
    g->Rectf(2.49f, 3.49f, 6.51f, 7.51f);    /* columns 2..6, rows 3..7 */
    m_rect_exact(e, 2.49, 3.49, 6.51, 7.51, c);
    colour_of(2, c, b);
    col(e, b);
    g->Rectf(10.51f, 3.51f, 14.49f, 7.49f);  /* columns 11..13, rows 4..6 */
    m_rect_exact(e, 10.51, 3.51, 14.49, 7.49, c);
    colour_of(3, c, b);
    col(e, b);
    g->Rectf(20.01f, (GLfloat)e->h - 2.99f, 21.99f, (GLfloat)e->h - 0.01f);   /* the top rows */
    m_rect_exact(e, 20.01, e->h - 2.99, 21.99, e->h - 0.01, c);
    check(e, "edges 0.01 from centres");
    /* the lowest left pixel is the first glReadPixels gives */
    clear_to(e, 0, 0, 0, 255);
    colour_of(4, c, b);
    col(e, b);
    g->Rectf(0.0f, 0.0f, 1.0f, 1.0f);
    px[0] = px[1] = px[2] = px[3] = 0;
    g->ReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    say(e, px[0] == (GLubyte)qdraw(c[0], e->rbits) && px[1] == (GLubyte)qdraw(c[1], e->gbits) &&
           px[2] == (GLubyte)qdraw(c[2], e->bbits), "pixel 0,0 is the lowest left", "%x %x %x", px[0], px[1], px[2]);
    g->ReadPixels(0, e->h - 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    say(e, px[0] == 0 && px[1] == 0 && px[2] == 0, "the top left is clear", "%x %x %x", px[0], px[1], px[2]);
    g->GetIntegerv(GL_SUBPIXEL_BITS, &sub);
    say(e, sub >= 4, "GL_SUBPIXEL_BITS", "%d", sub);
}

/* the fill rule (3.5.1): a fragment whose centre lies on an edge two
 * polygons share is produced by exactly one of them. Drawn with additive
 * blending of a quarter, a pixel drawn twice shows half */
static void s_fill(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    int x, y, twice = 0, holes = 0, once = 0, inside;
    int l = 0, r = 0, b = 0, t = 0;     /* edge pixels of the outline drawn */
    GLfloat q = 64 / 255.0f;
    clear_to(e, 0, 0, 0, 0);
    g->Enable(GL_BLEND);
    g->BlendFunc(GL_ONE, GL_ONE);
    g->Color4f(q, q, q, q);
    /* a quad with its corners on pixel centres, cut along a diagonal through
     * the centre of pixel (7, 6) */
    g->Begin(GL_TRIANGLES);
    vtx(e, 2.5, 2.5); vtx(e, 12.5, 2.5); vtx(e, 12.5, 10.5);
    vtx(e, 2.5, 2.5); vtx(e, 12.5, 10.5); vtx(e, 2.5, 10.5);
    g->End();
    /* a fan round the centre of pixel (20, 8), its outer vertices on centres */
    g->Begin(GL_TRIANGLE_FAN);
    vtx(e, 20.5, 8.5);
    vtx(e, 16.5, 4.5); vtx(e, 20.5, 3.5); vtx(e, 24.5, 4.5); vtx(e, 25.5, 8.5);
    vtx(e, 24.5, 12.5); vtx(e, 20.5, 13.5); vtx(e, 16.5, 12.5); vtx(e, 15.5, 8.5); vtx(e, 16.5, 4.5);
    g->End();
    read_all(e);
    for (y = 0; y < 16 && y < e->h; y++)
        for (x = 0; x < 30 && x < e->w; x++) {
            int v = got[(y * e->w + x) * 4 + 1];        /* green: 6 bits at 16 bpp, 8 at 32 */
            int half = v > 96;
            int any = v > 32;
            /* strictly inside the quad or the fan's octagon (its centre pixel included) */
            int in_quad = x >= 3 && x <= 11 && y >= 3 && y <= 9;
            int in_fan = (x >= 17 && x <= 23 && y >= 5 && y <= 11) || (x == 20 && (y == 4 || y == 12)) ||
                         (y == 8 && (x == 16 || x == 24));
            inside = in_quad || in_fan;
            if (half) twice++;
            if (inside && !any) holes++;
            if (any && !half) once++;
            if (y >= 3 && y <= 9 && any) { if (x == 2) l++; if (x == 12) r++; }
            if (x >= 3 && x <= 11 && any) { if (y == 2) b++; if (y == 10) t++; }
        }
    say(e, twice == 0 && holes == 0, "no pixel twice, none missing", "%d pixels drawn once, %d twice, %d holes",
        once, twice, holes);
    say(e, (l == 7) != (r == 7) && (b == 9) != (t == 9) && (l == 0 || l == 7) && (r == 0 || r == 7) &&
           (b == 0 || b == 9) && (t == 0 || t == 9), "outline edges: one of left/right, one of bottom/top",
        "left %d, right %d, bottom %d, top %d of 7/7/9/9", l, r, b, t);
    note(e, "the edges through pixel centres the rasteriser keeps (GL window coordinates): %s and %s",
         l == 7 ? "left" : r == 7 ? "right" : "?", t == 9 ? "top" : b == 9 ? "bottom" : "?");
}

/* GL_DITHER (4.1.7) at 16 bpp: a colour between two steps lands within one
 * step, and both neighbours occur; at 32 bpp nothing changes */
static void s_dither(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    int x, y, lo = 255, hi = 0, bad = 0;
    clear_to(e, 0, 0, 0, 255);
    g->Enable(GL_DITHER);
    g->Color4ub(100, 100, 100, 255);
    g->Rectf(0.0f, 0.0f, 16.0f, 16.0f);
    g->Disable(GL_DITHER);
    read_all(e);
    for (y = 0; y < 16; y++)
        for (x = 0; x < 16; x++) {
            int v = got[(y * e->w + x) * 4];
            if (v < lo) lo = v;
            if (v > hi) hi = v;
            if (e->rbits >= 8 ? v != 100 : (v < 100 - 255 / 31 - 1 || v > 100 + 255 / 31 + 1)) bad++;
        }
    if (e->rbits >= 8) {
        say(e, bad == 0, "8 bits: unchanged", "red %d..%d, %d off", lo, hi, bad);
    } else {
        say(e, bad == 0 && lo < hi, "within one step, both neighbours", "red %d..%d, %d off", lo, hi, bad);
    }
}

static int same_prefix(const GLubyte *s, const char *p)
{
    while (*p) if (!s || *s++ != (GLubyte)*p++) return 0;
    return 1;
}

static void s_errors(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    const GLubyte *s;
    g->Begin(GL_TRIANGLES);
    g->Begin(GL_TRIANGLES);
    g->End();
    expect_error(e, GL_INVALID_OPERATION, "glBegin inside glBegin");
    g->End();
    expect_error(e, GL_INVALID_OPERATION, "glEnd without glBegin");
    g->Begin(0x1234);
    expect_error(e, GL_INVALID_ENUM, "glBegin(bad)");
    g->Enable(0x1234);
    expect_error(e, GL_INVALID_ENUM, "glEnable(bad)");
    g->Begin(GL_POINTS);
    g->DepthFunc(GL_LESS);
    g->End();
    expect_error(e, GL_INVALID_OPERATION, "state between glBegin and glEnd");
    g->Viewport(0, 0, -1, 4);
    expect_error(e, GL_INVALID_VALUE, "glViewport negative");
    g->Viewport(0, 0, e->w, e->h);
    s = g->GetString(GL_VERSION);
    say(e, same_prefix(s, "1.1"), "GL_VERSION", "%s", s ? (const char *)s : "(null)");
    s = g->GetString(GL_EXTENSIONS);
    say(e, s && !s[0], "GL_EXTENSIONS empty (rule 1: nothing passed yet)", "%s", s ? (const char *)s : "(null)");
    s = g->GetString(GL_RENDERER);
    note(e, "GL_RENDERER %s, GL_VENDOR %s", s ? (const char *)s : "(null)",
         g->GetString(GL_VENDOR) ? (const char *)g->GetString(GL_VENDOR) : "(null)");
}

/* ------------------------------------------------------------ xform */

/* draws the triangles tri[] (object coordinates, z per vertex) with the
 * current matrices and puts them into the model with mvp and vp; smooth
 * colours from cs[] (NULL: flat colour c) */
static void draw_model(struct gls *e, const double *mvp, const double *vp, const double (*ov)[3], unsigned n,
                       const double (*cs)[4], const double *c)
{
    const struct gls_gl *g = &e->gl;
    unsigned k;
    struct mv v[3];
    g->Begin(GL_TRIANGLES);
    for (k = 0; k < n; k++) {
        double o[4];
        o[0] = ov[k][0]; o[1] = ov[k][1]; o[2] = ov[k][2]; o[3] = 1;
        if (cs) g->Color4f((GLfloat)cs[k][0], (GLfloat)cs[k][1], (GLfloat)cs[k][2], (GLfloat)cs[k][3]);
        else g->Color4f((GLfloat)c[0], (GLfloat)c[1], (GLfloat)c[2], (GLfloat)c[3]);
        g->Vertex3f((GLfloat)o[0], (GLfloat)o[1], (GLfloat)o[2]);
        project(mvp, vp, o, &v[k % 3]);
        {
            unsigned q;
            for (q = 0; q < 4; q++) v[k % 3].c[q] = cs ? cs[k][q] : c[q];
        }
        if (k % 3 == 2) m_tri(e, &v[0], &v[1], &v[2], cs ? NULL : c);
    }
    g->End();
}

static void vp_full(const struct gls *e, double *vp)
{
    vp[0] = 0; vp[1] = 0; vp[2] = e->w; vp[3] = e->h;
}

static void s_ortho(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const double q[6][3] = { { -7.3, -3.2, 0 }, { 6.1, -4.1, 0 }, { 2.2, 4.3, 0 },
                                    { -8.7, 1.1, 0.5 }, { -2.4, 4.6, 0.5 }, { -9.1, 4.4, 0.5 } };
    double p[16], vp[4], c[4];
    GLubyte b[4];
    clear_to(e, 0, 0, 0, 255);
    g->MatrixMode(GL_PROJECTION);
    g->LoadIdentity();
    g->Ortho(-10.0, 10.0, -5.0, 5.0, -1.0, 1.0);
    g->MatrixMode(GL_MODELVIEW);
    mat_ortho(p, -10, 10, -5, 5, -1, 1);
    vp_full(e, vp);
    colour_of(2, c, b);
    draw_model(e, p, vp, q, 6, NULL, c);
    check(e, "glOrtho(-10, 10, -5, 5)");
}

static void s_frustum(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const double q[6][3] = { { -1.6, -1.1, -2.0 }, { 1.7, -1.2, -4.5 }, { 1.4, 1.3, -6.0 },
                                    { -1.6, -1.1, -2.0 }, { 1.4, 1.3, -6.0 }, { -1.3, 1.2, -3.0 } };
    static const double cs[6][4] = { { 1, 0, 0, 1 }, { 0, 1, 0, 1 }, { 0, 0, 1, 1 },
                                     { 1, 0, 0, 1 }, { 0, 0, 1, 1 }, { 1, 1, 0, 1 } };
    double p[16], vp[4];
    clear_to(e, 0, 0, 0, 255);
    g->MatrixMode(GL_PROJECTION);
    g->LoadIdentity();
    g->Frustum(-1.0, 1.0, -0.75, 0.75, 1.5, 10.0);
    g->MatrixMode(GL_MODELVIEW);
    {   /* glFrustum's matrix (2.10.2) */
        double l = -1, r = 1, bo = -0.75, t = 0.75, n = 1.5, f = 10;
        int i;
        for (i = 0; i < 16; i++) p[i] = 0;
        p[0] = 2 * n / (r - l);
        p[5] = 2 * n / (t - bo);
        p[8] = (r + l) / (r - l);
        p[9] = (t + bo) / (t - bo);
        p[10] = -(f + n) / (f - n);
        p[11] = -1;
        p[14] = -2 * f * n / (f - n);
    }
    vp_full(e, vp);
    draw_model(e, p, vp, q, 6, cs, NULL);
    check(e, "glFrustum, colours perspective-correct");
}

/* translate, rotate, scale, load and multiply, against the model's own
 * matrices (rotations by 90 and 45 degrees, exact in the model) */
static void s_transforms(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const double tri[3][3] = { { 0, 0, 0 }, { 8, 0, 0 }, { 0, 6, 0 } };
    double proj[16], m[16], t[16], mvp[16], vp[4], c[4];
    GLubyte b[4];
    GLfloat mf[16], back[16];
    int i, ok;
    vp_full(e, vp);
    mat_ortho(proj, 0, e->w, 0, e->h, -1, 1);
    /* translate (20.3, 9.2), rotate 90 about z, scale (1.5, 2): x' = 20.3 - 2y, y' = 9.2 + 1.5x */
    clear_to(e, 0, 0, 0, 255);
    g->Translatef(20.3f, 9.2f, 0.0f);
    g->Rotatef(90.0f, 0.0f, 0.0f, 1.0f);
    g->Scalef(1.5f, 2.0f, 1.0f);
    mat_id(m);
    m[0] = 0; m[1] = 1.5; m[4] = -2; m[5] = 0; m[12] = 20.3; m[13] = 9.2;
    mat_mul(mvp, proj, m);
    colour_of(1, c, b);
    draw_model(e, mvp, vp, tri, 3, NULL, c);
    check(e, "translate, rotate 90, scale");
    /* rotate 45 about z after a translation */
    clear_to(e, 0, 0, 0, 255);
    g->LoadIdentity();
    g->Translatef(30.4f, 4.3f, 0.0f);
    g->Rotatef(45.0f, 0.0f, 0.0f, 2.0f);         /* the axis is normalised */
    mat_id(m);
    m[0] = m[5] = 0.70710678118654752;
    m[1] = 0.70710678118654752;
    m[4] = -0.70710678118654752;
    m[12] = 30.4; m[13] = 4.3;
    mat_mul(mvp, proj, m);
    colour_of(3, c, b);
    draw_model(e, mvp, vp, tri, 3, NULL, c);
    check(e, "rotate 45 about (0, 0, 2)");
    /* glLoadMatrixf and glMultMatrixf (column-major), and glGetFloatv back */
    clear_to(e, 0, 0, 0, 255);
    mat_id(t);
    t[0] = 2.0; t[5] = 0.5; t[12] = 3.1; t[13] = 2.2;            /* a scale and a translation */
    for (i = 0; i < 16; i++) mf[i] = (GLfloat)t[i];
    g->LoadMatrixf(mf);
    mat_id(m);
    m[4] = 0.5; m[13] = 1.3;                                      /* a shear: x' = x + y/2, y' = y + 1.3 */
    for (i = 0; i < 16; i++) mf[i] = (GLfloat)m[i];
    g->MultMatrixf(mf);
    mat_mul(t, t, m);
    g->GetFloatv(GL_MODELVIEW_MATRIX, back);
    ok = 1;
    for (i = 0; i < 16; i++) if (back[i] != (GLfloat)t[i]) ok = 0;
    say(e, ok, "glGetFloatv(GL_MODELVIEW_MATRIX)", "%s", ok ? "load * mult" : "differs");
    mat_mul(mvp, proj, t);
    colour_of(4, c, b);
    draw_model(e, mvp, vp, tri, 3, NULL, c);
    check(e, "glLoadMatrixf * glMultMatrixf");
    g->LoadIdentity();
}

/* the stacks' depths (GL 1.1's minimums, caps.c rows "xform/stacks") and
 * their errors (2.10.2) */
static void s_stacks(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLint max[3] = { 0, 0, 0 }, depth = 0;
    double c[4];
    GLubyte b[4];
    int i;
    g->GetIntegerv(GL_MAX_MODELVIEW_STACK_DEPTH, &max[0]);
    g->GetIntegerv(GL_MAX_PROJECTION_STACK_DEPTH, &max[1]);
    g->GetIntegerv(GL_MAX_TEXTURE_STACK_DEPTH, &max[2]);
    say(e, max[0] == 32 && max[1] == 2 && max[2] == 2, "GL_MAX_*_STACK_DEPTH", "%d %d %d", max[0], max[1], max[2]);
    clear_to(e, 0, 0, 0, 255);
    for (i = 0; i < 31; i++) {          /* to depth 32, a pixel to the right each */
        g->PushMatrix();
        g->Translatef(1.0f, 0.0f, 0.0f);
    }
    g->GetIntegerv(GL_MODELVIEW_STACK_DEPTH, &depth);
    expect_error(e, GL_NO_ERROR, "31 pushes");
    say(e, depth == 32, "GL_MODELVIEW_STACK_DEPTH", "%d", depth);
    g->PushMatrix();
    expect_error(e, GL_STACK_OVERFLOW, "a 32nd push");
    colour_of(1, c, b);
    col(e, b);
    g->Begin(GL_POINTS);
    vtx(e, 0.5, 2.5);
    g->End();
    m_set(e, 31, 2, c, 1);
    for (i = 0; i < 31; i++) g->PopMatrix();
    expect_error(e, GL_NO_ERROR, "31 pops");
    g->PopMatrix();
    expect_error(e, GL_STACK_UNDERFLOW, "a 32nd pop");
    colour_of(2, c, b);
    col(e, b);
    g->Begin(GL_POINTS);
    vtx(e, 0.5, 4.5);
    g->End();
    m_set(e, 0, 4, c, 1);
    check(e, "points after the pushes and the pops");
    g->MatrixMode(GL_PROJECTION);
    g->PushMatrix();
    expect_error(e, GL_NO_ERROR, "projection: one push");
    g->PushMatrix();
    expect_error(e, GL_STACK_OVERFLOW, "projection: a second push");
    g->PopMatrix();
    g->PopMatrix();
    expect_error(e, GL_STACK_UNDERFLOW, "projection: a second pop");
    g->MatrixMode(GL_TEXTURE);
    g->PushMatrix();
    g->PushMatrix();
    expect_error(e, GL_STACK_OVERFLOW, "texture: a second push");
    g->PopMatrix();
    g->MatrixMode(GL_MODELVIEW);
    g->MatrixMode(0x1234);
    expect_error(e, GL_INVALID_ENUM, "glMatrixMode(bad)");
    g->Ortho(1.0, 1.0, 0.0, 1.0, 0.0, 1.0);
    expect_error(e, GL_INVALID_VALUE, "glOrtho with left = right");
    g->Frustum(-1.0, 1.0, -1.0, 1.0, 0.0, 1.0);
    expect_error(e, GL_INVALID_VALUE, "glFrustum with near 0");
}

/* the window depth (2.10.1: (f - n)/2 z + (n + f)/2) through the depth
 * test against a cleared depth of 0.75 */
static void s_depth_range(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    double c[4], bg[4];
    GLubyte b[4];
    if (!e->dbits) return;
    g->MatrixMode(GL_PROJECTION);
    g->LoadIdentity();                  /* object z = clip z = NDC z */
    g->Ortho(0.0, e->w, 0.0, e->h, 1.0, -1.0);   /* z unchanged: near -1 maps to -1 */
    g->MatrixMode(GL_MODELVIEW);
    g->Enable(GL_DEPTH_TEST);
    g->ClearDepth(0.75);
    g->Clear(GL_DEPTH_BUFFER_BIT);
    clear_to(e, 0, 0, 0, 255);
    bg[0] = bg[1] = bg[2] = 0; bg[3] = 1;
    (void)bg;
    colour_of(1, c, b);
    col(e, b);
    /* z 0 -> window 0.5 < 0.75: drawn */
    g->Begin(GL_QUADS);
    g->Vertex3f(2, 2, 0); g->Vertex3f(12, 2, 0); g->Vertex3f(12, 12, 0); g->Vertex3f(2, 12, 0);
    g->End();
    m_rect(e, 2, 2, 12, 12, c);
    /* range (0.8, 1): z 0 -> 0.9 > 0.75: hidden */
    g->DepthRange(0.8, 1.0);
    colour_of(2, c, b);
    col(e, b);
    g->Begin(GL_QUADS);
    g->Vertex3f(14, 2, 0); g->Vertex3f(24, 2, 0); g->Vertex3f(24, 12, 0); g->Vertex3f(14, 12, 0);
    g->End();
    /* range (1, 0), reversed: z 0.8 -> 0.1: drawn */
    g->DepthRange(1.0, 0.0);
    colour_of(3, c, b);
    col(e, b);
    g->Begin(GL_QUADS);
    g->Vertex3f(26, 2, 0.8f); g->Vertex3f(36, 2, 0.8f); g->Vertex3f(36, 12, 0.8f); g->Vertex3f(26, 12, 0.8f);
    g->End();
    m_rect(e, 26, 2, 36, 12, c);
    /* range (0, 1) again: z 0.6 -> 0.8 > 0.75 hidden, z 0.4 -> 0.7 drawn */
    g->DepthRange(0.0, 1.0);
    colour_of(4, c, b);
    col(e, b);
    g->Begin(GL_QUADS);
    g->Vertex3f(38, 2, 0.6f); g->Vertex3f(48, 2, 0.6f); g->Vertex3f(48, 12, 0.6f); g->Vertex3f(38, 12, 0.6f);
    g->Vertex3f(50, 2, 0.4f); g->Vertex3f(60, 2, 0.4f); g->Vertex3f(60, 12, 0.4f); g->Vertex3f(50, 12, 0.4f);
    g->End();
    m_rect(e, 50, 2, 60, 12, c);
    check(e, "window z against a cleared 0.75");
    g->Disable(GL_DEPTH_TEST);
}

/* clipping (2.11): GL's clip volume is -w <= z <= w; x and y clip to the
 * viewport, not to the drawable */
static void s_clip(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    double c[4];
    GLubyte b[4];
    static const GLfloat zs[4] = { -0.99f, 0.99f, -1.01f, 1.01f };
    int k;
    clear_to(e, 0, 0, 0, 255);
    g->MatrixMode(GL_PROJECTION);
    g->LoadIdentity();
    g->Ortho(0.0, e->w, 0.0, e->h, 1.0, -1.0);   /* object z = NDC z */
    g->MatrixMode(GL_MODELVIEW);
    for (k = 0; k < 4; k++) {
        GLfloat x = 2.0f + 12.0f * k;
        colour_of(k + 1, c, b);
        col(e, b);
        g->Begin(GL_QUADS);
        g->Vertex3f(x, 2, zs[k]); g->Vertex3f(x + 10, 2, zs[k]); g->Vertex3f(x + 10, 12, zs[k]); g->Vertex3f(x, 12, zs[k]);
        g->End();
        if (k < 2) m_rect(e, x, 2, x + 10, 12, c);
    }
    check(e, "z -0.99 and 0.99 drawn, -1.01 and 1.01 clipped");
    /* a viewport of 20 x 12 at (8, 20): a triangle three times its size
     * draws only inside it */
    clear_to(e, 0, 0, 0, 255);
    g->Viewport(8, 20, 20, 12);
    g->MatrixMode(GL_PROJECTION);
    g->LoadIdentity();
    g->MatrixMode(GL_MODELVIEW);
    colour_of(5, c, b);
    col(e, b);
    g->Begin(GL_TRIANGLES);
    g->Vertex2f(-3.0f, -3.0f); g->Vertex2f(5.0f, -3.0f); g->Vertex2f(-3.0f, 5.0f);
    g->End();
    m_rect(e, 8, 20, 28, 32, c);
    check(e, "x and y clipped to the viewport");
}

/* GL_MAX_VIEWPORT_DIMS (caps.c row "xform/viewport-max"): a viewport of
 * 8192 x 8192 placed so the drawable sees part of it, and a larger one
 * clamped (2.10.1) */
static void s_viewport_max(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLint dims[2] = { 0, 0 }, vp[4];
    double c[4];
    GLubyte b[4];
    double x0 = 10, x1 = 30, y0 = 5, y1 = 20, ox = -4000, oy = -4000, s = 8192;
    g->GetIntegerv(GL_MAX_VIEWPORT_DIMS, dims);
    say(e, dims[0] == 8192 && dims[1] == 8192, "GL_MAX_VIEWPORT_DIMS", "%d %d", dims[0], dims[1]);
    clear_to(e, 0, 0, 0, 255);
    g->Viewport((GLint)ox, (GLint)oy, (GLsizei)s, (GLsizei)s);
    g->MatrixMode(GL_PROJECTION);
    g->LoadIdentity();
    g->MatrixMode(GL_MODELVIEW);
    colour_of(2, c, b);
    col(e, b);
    g->Rectf((GLfloat)((x0 - ox) / s * 2 - 1), (GLfloat)((y0 - oy) / s * 2 - 1), (GLfloat)((x1 - ox) / s * 2 - 1),
             (GLfloat)((y1 - oy) / s * 2 - 1));
    m_rect(e, x0, y0, x1, y1, c);
    check(e, "8192 x 8192 at -4000, -4000");
    g->Viewport(0, 0, 10000, 9000);
    g->GetIntegerv(GL_VIEWPORT, vp);
    say(e, vp[2] == 8192 && vp[3] == 8192, "a larger viewport clamped", "%d x %d", vp[2], vp[3]);
}

/* polygon offset (3.5.5): coplanar quads, the second pulled forward by
 * units -1 wins under GL_LESS, pushed back by +1 loses under GL_LEQUAL;
 * a tilted quad's slope factor */
static void s_offset(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    double c[4];
    GLubyte b[4];
    int k;
    if (!e->dbits) return;
    g->MatrixMode(GL_PROJECTION);
    g->LoadIdentity();
    g->Ortho(0.0, e->w, 0.0, e->h, 1.0, -1.0);
    g->MatrixMode(GL_MODELVIEW);
    g->Enable(GL_DEPTH_TEST);
    g->ClearDepth(1.0);
    g->Clear(GL_DEPTH_BUFFER_BIT);
    clear_to(e, 0, 0, 0, 255);
    for (k = 0; k < 4; k++) {           /* at z 0.2, 0.5, 0.8 (window 0.6, 0.75, 0.9) and tilted */
        GLfloat x = 2.0f + 14.0f * k, z = k == 0 ? 0.2f : k == 1 ? 0.5f : 0.8f;
        GLfloat z1 = k == 3 ? 0.9f : z;  /* k = 3: z from 0.1 at the left to 0.9 at the right */
        GLfloat z0 = k == 3 ? 0.1f : z;
        colour_of(1, c, b);
        col(e, b);
        g->DepthFunc(GL_LESS);
        g->Disable(GL_POLYGON_OFFSET_FILL);
        g->Begin(GL_QUADS);
        g->Vertex3f(x, 2, z0); g->Vertex3f(x + 12, 2, z1); g->Vertex3f(x + 12, 10, z1); g->Vertex3f(x, 10, z0);
        g->End();
        /* the same quad pulled forward: wins under LESS */
        g->Enable(GL_POLYGON_OFFSET_FILL);
        g->PolygonOffset(k == 3 ? -1.0f : 0.0f, -1.0f);
        colour_of(2, c, b);
        col(e, b);
        g->Begin(GL_QUADS);
        g->Vertex3f(x, 2, z0); g->Vertex3f(x + 12, 2, z1); g->Vertex3f(x + 12, 10, z1); g->Vertex3f(x, 10, z0);
        g->End();
        m_rect(e, x, 2, x + 12, 10, c);
        g->Disable(GL_POLYGON_OFFSET_FILL);
    }
    check(e, "pulled forward by units -1 (and factor -1 on the tilted quad)");
    /* the upper row: first the plain quads, then the pushed-back ones */
    clear_to(e, 0, 0, 0, 255);
    g->ClearDepth(1.0);
    g->Clear(GL_DEPTH_BUFFER_BIT);
    for (k = 0; k < 4; k++) {
        GLfloat x = 2.0f + 14.0f * k, z = k == 0 ? 0.2f : k == 1 ? 0.5f : 0.8f;
        GLfloat z1 = k == 3 ? 0.9f : z, z0 = k == 3 ? 0.1f : z;
        g->DepthFunc(GL_LESS);
        g->Disable(GL_POLYGON_OFFSET_FILL);
        colour_of(5, c, b);
        col(e, b);
        g->Begin(GL_QUADS);
        g->Vertex3f(x, 12, z0); g->Vertex3f(x + 12, 12, z1); g->Vertex3f(x + 12, 20, z1); g->Vertex3f(x, 20, z0);
        g->End();
        m_rect(e, x, 12, x + 12, 20, c);
        g->DepthFunc(GL_LEQUAL);
        g->Enable(GL_POLYGON_OFFSET_FILL);
        g->PolygonOffset(k == 3 ? 1.0f : 0.0f, 1.0f);
        colour_of(6, c, b);
        col(e, b);
        g->Begin(GL_QUADS);
        g->Vertex3f(x, 12, z0); g->Vertex3f(x + 12, 12, z1); g->Vertex3f(x + 12, 20, z1); g->Vertex3f(x, 20, z0);
        g->End();
        /* and without the offset, LEQUAL passes on the same quad */
        g->Disable(GL_POLYGON_OFFSET_FILL);
        colour_of(1, c, b);
        col(e, b);
        g->Begin(GL_QUADS);
        g->Vertex3f(x, 22, z0); g->Vertex3f(x + 12, 22, z1); g->Vertex3f(x + 12, 30, z1); g->Vertex3f(x, 30, z0);
        g->End();
        m_rect(e, x, 22, x + 12, 30, c);
    }
    check(e, "pushed back by units +1 loses under GL_LEQUAL");
    g->Disable(GL_POLYGON_OFFSET_FILL);
    g->Disable(GL_DEPTH_TEST);
    g->DepthFunc(GL_LESS);
}

/* ------------------------------------------------------------ raster */

static const GLenum funcs[8] = { GL_NEVER, GL_LESS, GL_EQUAL, GL_LEQUAL, GL_GREATER, GL_NOTEQUAL, GL_GEQUAL, GL_ALWAYS };

static int compare(GLenum f, double a, double b)  /* a FUNC b */
{
    switch (f) {
    case GL_NEVER: return 0;
    case GL_LESS: return a < b;
    case GL_EQUAL: return a == b;
    case GL_LEQUAL: return a <= b;
    case GL_GREATER: return a > b;
    case GL_NOTEQUAL: return a != b;
    case GL_GEQUAL: return a >= b;
    }
    return 1;
}

/* the alpha test (4.1.3): the fragment's alpha FUNC the reference; alphas
 * and references chosen so that the comparison never rests on rounding */
static void s_alpha(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const int alphas[4] = { 0, 64, 192, 255 };
    static const GLfloat refs[3] = { 0.0f, 0.5f, 1.0f };
    unsigned f, r, a;
    double c[4];
    g->ShadeModel(GL_FLAT);             /* the provoking vertex's alpha, not interpolated */
    for (r = 0; r < 3; r++) {
        clear_to(e, 0, 0, 0, 255);
        g->Enable(GL_ALPHA_TEST);
        for (f = 0; f < 8; f++) {
            g->AlphaFunc(funcs[f], refs[r]);
            for (a = 0; a < 4; a++) {
                double x = 1 + f * 7.0, y = 1 + a * 7.0;
                g->Color4ub(255, 128, (GLubyte)(a * 32), (GLubyte)alphas[a]);
                g->Rectf((GLfloat)x, (GLfloat)y, (GLfloat)(x + 6), (GLfloat)(y + 6));
                if (compare(funcs[f], alphas[a] / 255.0, refs[r])) {
                    c[0] = 1; c[1] = 128 / 255.0; c[2] = a * 32 / 255.0; c[3] = alphas[a] / 255.0;
                    m_rect(e, x, y, x + 6, y + 6, c);
                }
            }
        }
        g->Disable(GL_ALPHA_TEST);
        check(e, r == 0 ? "every function, reference 0" : r == 1 ? "every function, reference 0.5" : "every function, reference 1");
    }
}

/* a blend factor (4.1.6, tables 4.1, 4.2) for channel k */
static double factor(GLenum f, const double *s, const double *d, int k)
{
    switch (f) {
    case GL_ZERO: return 0;
    case GL_ONE: return 1;
    case GL_SRC_COLOR: return s[k];
    case GL_ONE_MINUS_SRC_COLOR: return 1 - s[k];
    case GL_DST_COLOR: return d[k];
    case GL_ONE_MINUS_DST_COLOR: return 1 - d[k];
    case GL_SRC_ALPHA: return s[3];
    case GL_ONE_MINUS_SRC_ALPHA: return 1 - s[3];
    case GL_DST_ALPHA: return d[3];
    case GL_ONE_MINUS_DST_ALPHA: return 1 - d[3];
    case GL_SRC_ALPHA_SATURATE: {
        double v = s[3] < 1 - d[3] ? s[3] : 1 - d[3];
        return k == 3 ? 1 : v;
    }
    }
    return 1;
}

static void s_blend(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLenum src[9] = { GL_ZERO, GL_ONE, GL_DST_COLOR, GL_ONE_MINUS_DST_COLOR, GL_SRC_ALPHA,
                                   GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA, GL_ONE_MINUS_DST_ALPHA, GL_SRC_ALPHA_SATURATE };
    static const GLenum dst[8] = { GL_ZERO, GL_ONE, GL_SRC_COLOR, GL_ONE_MINUS_SRC_COLOR, GL_SRC_ALPHA,
                                   GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA, GL_ONE_MINUS_DST_ALPHA };
    /* the pairs the games use (plan 5.1) besides every source with ZERO and
     * ONE with every destination */
    static const GLenum pairs[10][2] = {
        { GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA }, { GL_ONE, GL_ONE }, { GL_DST_COLOR, GL_ZERO },
        { GL_ZERO, GL_SRC_COLOR }, { GL_DST_COLOR, GL_SRC_COLOR }, { GL_ONE, GL_ONE_MINUS_SRC_ALPHA },
        { GL_ONE_MINUS_DST_COLOR, GL_ONE }, { GL_SRC_ALPHA_SATURATE, GL_ONE }, { GL_ZERO, GL_ONE_MINUS_SRC_COLOR },
        { GL_ONE_MINUS_DST_ALPHA, GL_DST_ALPHA } };
    GLenum list[40][2];
    unsigned n = 0, i, k;
    /* destination and source in the palette; alphas 96 and 64 */
    static const double dc[4] = { 128 / 255.0, 64 / 255.0, 1.0, 96 / 255.0 };
    static const double sc[4] = { 1.0, 96 / 255.0, 32 / 255.0, 64 / 255.0 };
    for (i = 0; i < 9; i++) { list[n][0] = src[i]; list[n][1] = GL_ZERO; n++; }
    for (i = 0; i < 8; i++) { list[n][0] = GL_ONE; list[n][1] = dst[i]; n++; }
    for (i = 0; i < 10; i++) { list[n][0] = pairs[i][0]; list[n][1] = pairs[i][1]; n++; }
    clear_to(e, 128, 64, 255, 96);
    g->Enable(GL_BLEND);
    g->ShadeModel(GL_FLAT);
    for (i = 0; i < n; i++) {
        double x = 1 + (i % 9) * 7.0, y = 1 + (i / 9) * 7.0, d[4], s[4], r[4];
        if (x + 6 > e->w || y + 6 > e->h) continue;
        g->BlendFunc(list[i][0], list[i][1]);
        g->Color4f((GLfloat)sc[0], (GLfloat)sc[1], (GLfloat)sc[2], (GLfloat)sc[3]);
        g->Rectf((GLfloat)x, (GLfloat)y, (GLfloat)(x + 6), (GLfloat)(y + 6));
        for (k = 0; k < 4; k++) {
            /* what the target holds: the bits it has (no alpha: 1) */
            int b = bits_of(e, k);
            d[k] = b ? qdraw(dc[k], b) / 255.0 : 1.0;
            s[k] = sc[k];
        }
        for (k = 0; k < 4; k++) {
            r[k] = s[k] * factor(list[i][0], s, d, (int)k) + d[k] * factor(list[i][1], s, d, (int)k);
            if (r[k] > 1) r[k] = 1;
        }
        {
            int x0 = (int)x, y0 = (int)y, xx, yy;
            for (yy = y0; yy < y0 + 6; yy++)
                for (xx = x0; xx < x0 + 6; xx++) m_set(e, xx, yy, r, 2);
        }
    }
    g->Disable(GL_BLEND);
    check(e, "27 factor pairs on a destination with alpha 96");
}

/* the depth test (4.1.6) with every function, the depth mask */
static void s_depth(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLfloat zs[3] = { -0.5f, 0.0f, 0.5f };      /* window 0.25, 0.5, 0.75 */
    unsigned f, k;
    double c[4];
    GLubyte b[4];
    if (!e->dbits) return;
    g->MatrixMode(GL_PROJECTION);
    g->LoadIdentity();
    g->Ortho(0.0, e->w, 0.0, e->h, 1.0, -1.0);
    g->MatrixMode(GL_MODELVIEW);
    g->Enable(GL_DEPTH_TEST);
    clear_to(e, 0, 0, 0, 255);
    g->ClearDepth(1.0);
    g->Clear(GL_DEPTH_BUFFER_BIT);
    /* a base quad at window z 0.5 in every cell (LESS against the clear 1) */
    colour_of(1, c, b);
    col(e, b);
    g->DepthFunc(GL_LESS);
    for (f = 0; f < 8; f++)
        for (k = 0; k < 3; k++) {
            GLfloat x = 1.0f + f * 7.0f, y = 1.0f + k * 7.0f;
            g->Begin(GL_QUADS);
            g->Vertex3f(x, y, 0); g->Vertex3f(x + 6, y, 0); g->Vertex3f(x + 6, y + 6, 0); g->Vertex3f(x, y + 6, 0);
            g->End();
            m_rect(e, x, y, x + 6, y + 6, c);
        }
    /* then a quad at 0.25, 0.5 (the same geometry: the same depths, 2.14
     * invariance), 0.75 with each function */
    for (f = 0; f < 8; f++) {
        g->DepthFunc(funcs[f]);
        for (k = 0; k < 3; k++) {
            GLfloat x = 1.0f + f * 7.0f, y = 1.0f + k * 7.0f;
            colour_of(2 + (int)k, c, b);
            col(e, b);
            g->Begin(GL_QUADS);
            g->Vertex3f(x, y, zs[k]); g->Vertex3f(x + 6, y, zs[k]); g->Vertex3f(x + 6, y + 6, zs[k]); g->Vertex3f(x, y + 6, zs[k]);
            g->End();
            if (compare(funcs[f], zs[k], 0.0)) m_rect(e, x, y, x + 6, y + 6, c);
        }
    }
    check(e, "every function against 0.5");
    /* the depth mask: a quad drawn with writes off leaves the depth, a
     * second one behind the first still passes LESS against the old value */
    clear_to(e, 0, 0, 0, 255);
    g->Clear(GL_DEPTH_BUFFER_BIT);
    g->DepthFunc(GL_LESS);
    g->DepthMask(GL_FALSE);
    colour_of(1, c, b);
    col(e, b);
    g->Begin(GL_QUADS);
    g->Vertex3f(2, 2, -0.5f); g->Vertex3f(20, 2, -0.5f); g->Vertex3f(20, 20, -0.5f); g->Vertex3f(2, 20, -0.5f);
    g->End();
    g->DepthMask(GL_TRUE);
    colour_of(2, c, b);
    col(e, b);
    g->Begin(GL_QUADS);
    g->Vertex3f(2, 2, 0.5f); g->Vertex3f(20, 2, 0.5f); g->Vertex3f(20, 20, 0.5f); g->Vertex3f(2, 20, 0.5f);
    g->End();
    m_rect(e, 2, 2, 20, 20, c);
    /* the test off: no test, and no depth write either (4.1.6) */
    g->Disable(GL_DEPTH_TEST);
    colour_of(3, c, b);
    col(e, b);
    g->Begin(GL_QUADS);
    g->Vertex3f(24, 2, -0.9f); g->Vertex3f(40, 2, -0.9f); g->Vertex3f(40, 20, -0.9f); g->Vertex3f(24, 20, -0.9f);
    g->End();
    g->Enable(GL_DEPTH_TEST);
    colour_of(4, c, b);
    col(e, b);
    g->Begin(GL_QUADS);
    g->Vertex3f(24, 2, 0.5f); g->Vertex3f(40, 2, 0.5f); g->Vertex3f(40, 20, 0.5f); g->Vertex3f(24, 20, 0.5f);
    g->End();
    m_rect(e, 24, 2, 40, 20, c);
    check(e, "depth mask off, test off: no depth written");
    g->Disable(GL_DEPTH_TEST);
}

static void s_colormask(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    double c[4];
    clear_to(e, 64, 64, 64, 64);
    g->ColorMask(GL_TRUE, GL_FALSE, GL_FALSE, GL_TRUE);
    g->Color4ub(255, 255, 255, 255);
    g->Rectf(2.0f, 2.0f, 20.0f, 20.0f);
    g->ColorMask(GL_FALSE, GL_TRUE, GL_FALSE, GL_FALSE);
    g->Color4ub(0, 128, 0, 0);
    g->Rectf(22.0f, 2.0f, 40.0f, 20.0f);
    g->ColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    g->Color4ub(255, 0, 255, 0);
    g->Rectf(42.0f, 2.0f, 60.0f, 20.0f);
    g->ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    c[0] = 1; c[1] = 64 / 255.0; c[2] = 64 / 255.0; c[3] = 1;
    m_rect(e, 2, 2, 20, 20, c);
    c[0] = 64 / 255.0; c[1] = 128 / 255.0; c[2] = 64 / 255.0; c[3] = 64 / 255.0;
    m_rect(e, 22, 2, 40, 20, c);
    check(e, "red and alpha, green, none");
}

/* GL's stencil operations on a value v (4.1.4): INCR and DECR saturate */
static int sop(GLenum op, int v, int ref, int wmask)
{
    int r;
    switch (op) {
    case GL_ZERO: r = 0; break;
    case GL_REPLACE: r = ref; break;
    case GL_INCR: r = v < 255 ? v + 1 : 255; break;
    case GL_DECR: r = v > 0 ? v - 1 : 0; break;
    case GL_INVERT: r = ~v & 255; break;
    default: r = v; break;
    }
    return (v & ~wmask) | (r & wmask);
}

/* the stencil test and operations (4.1.4), shown by a pass per stencil
 * value that draws only where the stencil equals it */
static void s_stencil(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static int sv[GLS_MAX_W * GLS_MAX_H];
    /* rectangles (x0, y0, x1, y1), the function, reference, masks and ops of each pass */
    struct pass { int x0, y0, x1, y1; GLenum func; int ref, vmask, wmask; GLenum fail, zpass; };
    static const struct pass ps[] = {
        { 2, 2, 30, 30, GL_ALWAYS, 1, 255, 255, GL_KEEP, GL_REPLACE },     /* 1 in A */
        { 16, 10, 46, 40, GL_ALWAYS, 0, 255, 255, GL_KEEP, GL_INCR },      /* +1 in B */
        { 10, 18, 40, 24, GL_EQUAL, 2, 255, 255, GL_KEEP, GL_INCR },       /* 2 -> 3 in A and B */
        { 34, 4, 60, 34, GL_LESS, 0, 255, 255, GL_KEEP, GL_DECR },         /* 0 < v: v - 1; 0 stays */
        { 4, 32, 26, 44, GL_NOTEQUAL, 1, 255, 255, GL_ZERO, GL_INVERT },   /* v != 1: ~v; v == 1: 0 */
        { 40, 30, 62, 44, GL_GEQUAL, 0, 1, 0x0f, GL_KEEP, GL_INVERT },     /* (0 >= v & 1): low bits inverted */
        { 50, 2, 62, 20, GL_GREATER, 3, 255, 255, GL_REPLACE, GL_KEEP },   /* 3 > v: keep; else 3 */
        { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    };
    unsigned p;
    int x, y, v, pass_ok = 1;
    if (!e->sbits) {
        /* no stencil buffer: the test passes and nothing is stored (4.1.4) */
        double c[4];
        clear_to(e, 0, 0, 0, 255);
        g->Enable(GL_STENCIL_TEST);
        g->StencilFunc(GL_NEVER, 0, 255);
        g->Color4ub(255, 0, 0, 255);
        g->Rectf(2, 2, 20, 20);
        g->Disable(GL_STENCIL_TEST);
        c[0] = 1; c[1] = 0; c[2] = 0; c[3] = 1;
        m_rect(e, 2, 2, 20, 20, c);
        check(e, "no stencil buffer: the test passes");
        return;
    }
    for (y = 0; y < e->h; y++)
        for (x = 0; x < e->w; x++) sv[y * e->w + x] = 0;
    clear_to(e, 0, 0, 0, 255);
    g->ClearStencil(0);
    g->Clear(GL_STENCIL_BUFFER_BIT);
    g->Enable(GL_STENCIL_TEST);
    g->ColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    for (p = 0; ps[p].x1; p++) {
        const struct pass *q = &ps[p];
        g->StencilFunc(q->func, q->ref, (GLuint)q->vmask);
        g->StencilMask((GLuint)q->wmask);
        g->StencilOp(q->fail, GL_KEEP, q->zpass);
        g->Rectf((GLfloat)q->x0, (GLfloat)q->y0, (GLfloat)q->x1, (GLfloat)q->y1);
        for (y = q->y0; y < q->y1 && y < e->h; y++)
            for (x = q->x0; x < q->x1 && x < e->w; x++) {
                int *s = &sv[y * e->w + x];
                int pass = compare(q->func, q->ref & q->vmask, *s & q->vmask);
                *s = sop(pass ? q->zpass : q->fail, *s, q->ref, q->wmask);
            }
    }
    g->StencilMask(255);
    g->ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    g->StencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    /* reveal: every value that occurs gets its own colour */
    for (v = 0; v < 256 && pass_ok; v++) {
        int any = 0;
        for (y = 0; y < e->h && !any; y++)
            for (x = 0; x < e->w; x++) if (sv[y * e->w + x] == v) { any = 1; break; }
        if (!any) continue;
        {
            double c[4];
            GLubyte b[4];
            colour_of(v % 11 + 1, c, b);
            col(e, b);
            g->StencilFunc(GL_EQUAL, v, 255);
            g->Rectf(0.0f, 0.0f, (GLfloat)e->w, (GLfloat)e->h);
            for (y = 0; y < e->h; y++)
                for (x = 0; x < e->w; x++) if (sv[y * e->w + x] == v) m_set(e, x, y, c, 1);
        }
    }
    g->Disable(GL_STENCIL_TEST);
    check(e, "REPLACE, INCR, DECR, ZERO, INVERT under masks and functions");
    /* the z-fail operation: a depth test that fails increments */
    if (e->dbits) {
        double c[4];
        GLubyte b[4];
        clear_to(e, 0, 0, 0, 255);
        g->ClearDepth(0.0);
        g->ClearStencil(5);
        g->Clear(GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
        g->ClearDepth(1.0);
        g->Enable(GL_DEPTH_TEST);
        g->Enable(GL_STENCIL_TEST);
        g->ColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        g->StencilFunc(GL_ALWAYS, 0, 255);
        g->StencilOp(GL_KEEP, GL_INCR, GL_ZERO);
        g->Rectf(4, 4, 24, 24);         /* depth fails everywhere: 5 -> 6 */
        g->ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        g->Disable(GL_DEPTH_TEST);
        g->StencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
        g->StencilFunc(GL_EQUAL, 6, 255);
        colour_of(2, c, b);
        col(e, b);
        g->Rectf(0.0f, 0.0f, (GLfloat)e->w, (GLfloat)e->h);
        g->Disable(GL_STENCIL_TEST);
        g->ClearStencil(0);
        m_rect(e, 4, 4, 24, 24, c);
        check(e, "z-fail INCR");
    }
}

/* polygon mode (3.5.4): GL_LINE draws the edges, GL_POINT the vertices */
static void s_polymode(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    int x, y, edge = 0, inner = 0;
    double c[4];
    GLubyte b[4];
    clear_to(e, 0, 0, 0, 255);
    g->PolygonMode(GL_FRONT_AND_BACK, GL_LINE);
    colour_of(1, c, b);
    col(e, b);
    g->Rectf(4.5f, 4.5f, 30.5f, 20.5f);
    g->PolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    read_all(e);
    for (y = 0; y < 26; y++)
        for (x = 0; x < 36; x++) {
            int lit = got[(y * e->w + x) * 4] || got[(y * e->w + x) * 4 + 1] || got[(y * e->w + x) * 4 + 2];
            int on_edge = ((x == 4 || x == 30) && y >= 4 && y <= 20) || ((y == 4 || y == 20) && x >= 4 && x <= 30);
            int in = x >= 6 && x <= 28 && y >= 6 && y <= 18;
            if (lit && in) inner++;
            if (lit && on_edge) edge++;
        }
    say(e, inner == 0 && edge >= 2 * (25 + 15), "GL_LINE: the outline, an empty inside", "%d edge pixels, %d inside",
        edge, inner);
    clear_to(e, 0, 0, 0, 255);
    g->PolygonMode(GL_FRONT, GL_POINT);
    g->PolygonMode(GL_BACK, GL_FILL);
    colour_of(2, c, b);
    col(e, b);
    g->Begin(GL_TRIANGLES);             /* counter-clockwise: front, drawn as its vertices */
    vtx(e, 6.5, 6.5); vtx(e, 30.5, 6.5); vtx(e, 6.5, 20.5);
    g->End();
    g->PolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    m_set(e, 6, 6, c, 1);
    m_set(e, 30, 6, c, 1);
    m_set(e, 6, 20, c, 1);
    check(e, "GL_POINT on the front face: the three vertices");
}

/* ------------------------------------------------------------ read */

/* a picture of distinct pixels: points at every centre */
static void pattern(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    int x, y;
    clear_to(e, 0, 0, 0, 255);
    g->Begin(GL_POINTS);
    for (y = 0; y < e->h; y++)
        for (x = 0; x < e->w; x++) {
            double c[4];
            c[0] = pal[(x + y) % 6] / 255.0;
            c[1] = pal[(x / 6 + y * 5) % 6] / 255.0;
            c[2] = pal[(x * 7 + y / 6) % 6] / 255.0;
            c[3] = pal[(x + 2 * y) % 6] / 255.0;
            g->Color4f((GLfloat)c[0], (GLfloat)c[1], (GLfloat)c[2], (GLfloat)c[3]);
            vtx(e, x + 0.5, y + 0.5);
            m_set(e, x, y, c, 1);
        }
    g->End();
}

static void s_read_full(struct gls *e)
{
    pattern(e);
    check(e, "every pixel distinct, GL_RGBA bytes");
}

/* the components of one model pixel in `format` as floats */
static unsigned comps(GLenum format, const GLubyte *px, double *o)
{
    double r = px[0] / 255.0, g = px[1] / 255.0, b = px[2] / 255.0, a = px[3] / 255.0, l = r + g + b;
    if (l > 1) l = 1;
    switch (format) {
    case GL_RED: o[0] = r; return 1;
    case GL_GREEN: o[0] = g; return 1;
    case GL_BLUE: o[0] = b; return 1;
    case GL_ALPHA: o[0] = a; return 1;
    case GL_LUMINANCE: o[0] = l; return 1;
    case GL_LUMINANCE_ALPHA: o[0] = l; o[1] = a; return 2;
    case GL_RGB: o[0] = r; o[1] = g; o[2] = b; return 3;
    default: o[0] = r; o[1] = g; o[2] = b; o[3] = a; return 4;
    }
}

/* sub-rectangles in every colour format and both types under pack
 * alignments 1, 2, 4, 8 (4.3.2, table 4.5): the values, and the row
 * padding left as it was */
static void s_read_formats(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLenum formats[8] = { GL_RGBA, GL_RGB, GL_RED, GL_GREEN, GL_BLUE, GL_ALPHA, GL_LUMINANCE,
                                       GL_LUMINANCE_ALPHA };
    static const char *const fnames[8] = { "RGBA", "RGB", "RED", "GREEN", "BLUE", "ALPHA", "LUMINANCE",
                                           "LUMINANCE_ALPHA" };
    static const int aligns[4] = { 1, 2, 4, 8 };
    static unsigned char buf[4 * 4 * 16 * 16 + 64];
    const int rx = 3, ry = 5, rw = 13, rh = 7;
    unsigned f, t, a;
    int bad = 0, cases = 0;
    char first[96];
    first[0] = 0;
    pattern(e);
    if (!check(e, "the picture read")) return;
    for (f = 0; f < 8; f++)
        for (t = 0; t < 2; t++)
            for (a = 0; a < 4; a++) {
                GLenum type = t ? GL_FLOAT : GL_UNSIGNED_BYTE;
                unsigned es = t ? 4 : 1, nc = 0, row, stride, i;
                int x, y, ok = 1;
                double tmp[4];
                nc = comps(formats[f], want, tmp);
                row = (unsigned)rw * nc * es;
                stride = es >= (unsigned)aligns[a] ? row : (row + (unsigned)aligns[a] - 1) / (unsigned)aligns[a] * (unsigned)aligns[a];
                for (i = 0; i < sizeof buf; i++) buf[i] = 0xcd;
                g->PixelStorei(GL_PACK_ALIGNMENT, aligns[a]);
                g->ReadPixels(rx, ry, rw, rh, formats[f], type, buf);
                cases++;
                for (y = 0; y < rh && ok; y++) {
                    for (x = 0; x < rw && ok; x++) {
                        const GLubyte *px = &want[((ry + y) * e->w + rx + x) * 4];
                        double v[4];
                        unsigned k;
                        comps(formats[f], px, v);
                        for (k = 0; k < nc; k++) {
                            const unsigned char *p = buf + y * stride + (x * nc + k) * es;
                            if (t) {
                                float fv;
                                double d;
                                unsigned char *q = (unsigned char *)&fv;
                                unsigned z;
                                for (z = 0; z < 4; z++) q[z] = p[z];
                                d = fv - v[k];
                                if (d < -1e-6 || d > 1e-6) ok = 0;
                            } else {
                                int want_b = (int)(v[k] * 255 + 0.5), dd = (int)*p - want_b;
                                if (dd < -(formats[f] >= GL_LUMINANCE) || dd > (formats[f] >= GL_LUMINANCE)) ok = 0;
                            }
                        }
                    }
                    /* the padding after the row's data */
                    for (i = row; i < stride && ok; i++) if (buf[y * stride + i] != 0xcd) ok = 0;
                }
                for (i = stride * (unsigned)rh; i < stride * (unsigned)rh + 16; i++) if (buf[i] != 0xcd) ok = 0;
                if (!ok) {
                    if (!bad) {
                        unsigned n = 0;
                        const char *s = fnames[f];
                        while (*s && n < sizeof first - 16) first[n++] = *s++;
                        first[n++] = ' ';
                        s = t ? "FLOAT" : "UNSIGNED_BYTE";
                        while (*s && n < sizeof first - 8) first[n++] = *s++;
                        first[n++] = ' ';
                        first[n++] = (char)('0' + aligns[a]);
                        first[n] = 0;
                    }
                    bad++;
                }
            }
    g->PixelStorei(GL_PACK_ALIGNMENT, 4);
    say(e, bad == 0, "13x7 at 3,5: 8 formats x 2 types x 4 alignments", "%d of %d cases wrong%s%s", bad, cases,
        bad ? ", first " : "", first);
}

/* a rectangle over the drawable's top left corner: what lies inside is
 * read, the rest of the buffer is left alone (its values are undefined) */
static void s_read_clip(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static GLubyte buf[10 * 8 * 4];
    int x, y, ok = 1, outside_kept = 1;
    unsigned i;
    pattern(e);
    for (i = 0; i < sizeof buf; i++) buf[i] = 0xcd;
    g->ReadPixels(-3, e->h - 4, 10, 8, GL_RGBA, GL_UNSIGNED_BYTE, buf);
    for (y = 0; y < 8; y++)
        for (x = 0; x < 10; x++) {
            int wx = x - 3, wy = e->h - 4 + y, k;
            const GLubyte *p = buf + (y * 10 + x) * 4;
            if (wx >= 0 && wy < e->h) {
                for (k = 0; k < 4; k++) if (p[k] != want[(wy * e->w + wx) * 4 + k]) ok = 0;
            } else {
                for (k = 0; k < 4; k++) if (p[k] != 0xcd) outside_kept = 0;
            }
        }
    say(e, ok, "10x8 at -3,h-4: the part inside", "%s", ok ? "as drawn" : "differs");
    say(e, outside_kept, "10x8 at -3,h-4: the part outside not written", "%s", outside_kept ? "kept" : "written");
}

/* ------------------------------------------------------------ the list */

const struct gls_scene gls_scenes[] = {
    { "basic", "clear", s_clear },
    { "basic", "clear-scissor", s_clear_scissor },
    { "basic", "viewport", s_viewport },
    { "basic", "scissor", s_scissor },
    { "basic", "points", s_points },
    { "basic", "lines", s_lines },
    { "basic", "polygons", s_polygons },
    { "basic", "smooth", s_smooth },
    { "basic", "flat", s_flat },
    { "basic", "cull", s_cull },
    { "basic", "centres", s_centres },
    { "basic", "fill", s_fill },
    { "basic", "dither", s_dither },
    { "basic", "errors", s_errors },
    { "xform", "ortho", s_ortho },
    { "xform", "frustum", s_frustum },
    { "xform", "transforms", s_transforms },
    { "xform", "stacks", s_stacks },
    { "xform", "depth-range", s_depth_range },
    { "xform", "clip", s_clip },
    { "xform", "viewport-max", s_viewport_max },
    { "xform", "offset", s_offset },
    { "raster", "alpha", s_alpha },
    { "raster", "blend", s_blend },
    { "raster", "depth", s_depth },
    { "raster", "colormask", s_colormask },
    { "raster", "stencil", s_stencil },
    { "raster", "polymode", s_polymode },
    { "read", "full", s_read_full },
    { "read", "formats", s_read_formats },
    { "read", "clip", s_read_clip },
    { NULL, NULL, NULL },
};

static int selected(const struct gls_scene *s, const char *const *only, unsigned nonly)
{
    unsigned i;
    if (!nonly) return 1;
    for (i = 0; i < nonly; i++) {
        const char *o = only[i], *g = s->group;
        while (*g && *o == *g) o++, g++;
        if (*g) continue;
        if (!*o) return 1;              /* the group */
        if (*o == '/') {                /* group/name */
            const char *n = s->name;
            o++;
            while (*n && *o == *n) o++, n++;
            if (!*n && !*o) return 1;
        }
    }
    return 0;
}

unsigned gls_run(struct gls *e, const char *const *only, unsigned nonly)
{
    unsigned i, before = e->fails;
    GLint bits;
    e->gl.GetIntegerv(GL_RED_BITS, &bits); e->rbits = bits;
    e->gl.GetIntegerv(GL_GREEN_BITS, &bits); e->gbits = bits;
    e->gl.GetIntegerv(GL_BLUE_BITS, &bits); e->bbits = bits;
    e->gl.GetIntegerv(GL_ALPHA_BITS, &bits); e->abits = bits;
    e->gl.GetIntegerv(GL_DEPTH_BITS, &bits); e->dbits = bits;
    e->gl.GetIntegerv(GL_STENCIL_BITS, &bits); e->sbits = bits;
    for (i = 0; gls_scenes[i].group; i++) {
        const struct gls_scene *s = &gls_scenes[i];
        unsigned n = 0;
        const char *p;
        int k;
        if (!selected(s, only, nonly)) continue;
        for (p = s->group; *p && n < sizeof cur_name - 2; p++) cur_name[n++] = *p;
        cur_name[n++] = '/';
        for (p = s->name; *p && n < sizeof cur_name - 1; p++) cur_name[n++] = *p;
        cur_name[n] = 0;
        for (k = 0; k < MAXPX; k++) care[k] = 0;
        reset(e);
        s->run(e);
        e->gl.Finish();
        {
            GLenum err = e->gl.GetError();
            if (err != GL_NO_ERROR) say(e, 0, "left a GL error", "%x", err);
            while (e->gl.GetError() != GL_NO_ERROR) { }
        }
    }
    return e->fails - before;
}
