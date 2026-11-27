/* SPDX-License-Identifier: MIT */
/*
 * scenes_get.c - the scenes of queries and the exceptions
 * (docs/history/plans/gl11-plan.md 5, WP9): `basic/get-all` (every glGet and
 * glIsEnabled name of GL 1.1, and of 1.2, 1.3 and 1.4 while they or the
 * extension rows that also bring them are in force, gettab.h),
 * `core14/get-all` (docs/history/plans/gl14-plan.md WP8: every name 1.4's tables
 * add, answered by the version alone), `index` (E1: colour index in an
 * RGBA context) and `accum` (E2: no accumulation buffer). Written against
 * the GL API and judged against GL's rules (scenes_int.h).
 */
#include "scenes_int.h"
#include "gettab.h"

#define SENT_D (-12345.678)
#define SENT_F (-4321.5f)
#define SENT_I 0x5a5a5a5a
#define SENT_B 0xa5

static double absd(double v) { return v < 0 ? -v : v; }
static int matrix_noted;               /* basic/get-all's note, once a run */

static int close_to(double a, double b)
{
    double m = absd(b);
    return absd(a - b) <= 1e-6 * (m > 1.0 ? m : 1.0);
}

/* a mask that is all ones: the unsigned value, -1 (an implementation that
 * keeps it signed) or the bits the buffer has */
static int all_ones(const struct gls *e, GLenum p, double d)
{
    if (d == 4294967295.0 || d == -1.0) return 1;
    if (p == GL_STENCIL_VALUE_MASK || p == GL_STENCIL_WRITEMASK) return d == (double)((1u << e->sbits) - 1u);
    return 0;
}

/* glGetIntegerv's value for glGetDoublev's d (6.1.2); *tol: what an
 * implementation may differ by (the rounding of a half, the colour
 * mapping's last bits computed in single precision) */
static double int_of(const struct gt_row *r, double d, double *tol)
{
    *tol = 0;
    switch (r->type) {
    case GT_M:
        return d;
    case GT_C:
        *tol = 256;
        if (d >= 1.0) return 2147483647.0;
        if (d <= -1.0) return -2147483648.0;
        return d * 2147483647.5;
    case GT_F: case GT_X:
        *tol = 1;
        return d;
    default:
        return d;
    }
}

/* GL 1.3's GL_COMPRESSED_TEXTURE_FORMATS (3.8.1, table 6.26): as many
 * values as GL_NUM_COMPRESSED_TEXTURE_FORMATS says, in glGetIntegerv and
 * glGetDoublev alike, none a generic compressed format and nothing beyond
 * them (gl/: none, X3; another GL lists its formats) */
#define CF_MAX 256
static int compressed_formats(struct gls *e, const struct gt_row *r)
{
    const struct gls_gl *g = &e->gl;
    static GLint iv[CF_MAX + 4];
    static GLdouble d[CF_MAX + 4];
    GLint n = -1, k;
    GLenum err;
    g->GetIntegerv(GL_NUM_COMPRESSED_TEXTURE_FORMATS, &n);
    if ((err = g->GetError()) != GL_NO_ERROR || n < 0 || n > CF_MAX) {
        gls_say(e, 0, r->name, "GL_NUM_COMPRESSED_TEXTURE_FORMATS %d (glGetError %x; at most %d judged)", n, err, CF_MAX);
        return 0;
    }
    for (k = 0; k < CF_MAX + 4; k++) { iv[k] = SENT_I; d[k] = SENT_D; }
    g->GetIntegerv(r->pname, iv);
    g->GetDoublev(r->pname, d);
    if ((err = g->GetError()) != GL_NO_ERROR) {
        gls_say(e, 0, r->name, "glGetError %x", err);
        return 0;
    }
    for (k = 0; k < n + 4; k++) {
        int ok = k < n ? iv[k] != SENT_I && d[k] == (GLdouble)iv[k] &&
                         (iv[k] < GL_COMPRESSED_ALPHA || iv[k] > GL_COMPRESSED_RGBA)
                       : iv[k] == SENT_I && d[k] == SENT_D;
        if (!ok) {
            gls_say(e, 0, r->name, "[%d] of %d: 0x%x", k, n, iv[k]);
            return 0;
        }
    }
    (void)g->IsEnabled(r->pname);
    if ((err = g->GetError()) != GL_INVALID_ENUM) {
        gls_say(e, 0, r->name, "glIsEnabled of a name that is no enable: glGetError %x", err);
        return 0;
    }
    return 1;
}

/* one name: no error, n values in every form, the forms agree, the value
 * GL's; 1: judged right, 0: wrong (said), -1: not answered (counted) */
static int one(struct gls *e, const struct gt_row *r, unsigned *open, unsigned *limits)
{
    const struct gls_gl *g = &e->gl;
    GLdouble d[20];
    GLfloat f[20];
    GLint iv[20];
    GLboolean b[20];
    GLenum err;
    unsigned k, n = r->n;
    for (k = 0; k < 20; k++) { d[k] = SENT_D; f[k] = SENT_F; iv[k] = SENT_I; b[k] = SENT_B; }
    while (g->GetError() != GL_NO_ERROR) { }
    if (r->pname == GL_COMPRESSED_TEXTURE_FORMATS) return compressed_formats(e, r);    /* a count of its own */
    g->GetDoublev(r->pname, d);
    err = g->GetError();
    if (err == GL_INVALID_ENUM && (r->flags & GT_LIMIT)) {
        (*limits)++;
        return -1;
    }
    if (err == GL_INVALID_ENUM && ((GT_OPEN_OWNERS >> r->owner) & 1)) {
        open[r->owner]++;
        return -1;
    }
    if (err != GL_NO_ERROR) {
        gls_say(e, 0, r->name, "glGetDoublev: glGetError %x", err);
        return 0;
    }
    g->GetFloatv(r->pname, f);
    g->GetIntegerv(r->pname, iv);
    g->GetBooleanv(r->pname, b);
    if ((err = g->GetError()) != GL_NO_ERROR) {
        gls_say(e, 0, r->name, "glGetFloatv, glGetIntegerv or glGetBooleanv: glGetError %x", err);
        return 0;
    }
    for (k = n; k < 20; k++)
        if (d[k] != SENT_D || f[k] != SENT_F || iv[k] != SENT_I || b[k] != SENT_B) {
            gls_say(e, 0, r->name, "value %u written beyond its %u", k, n);
            return 0;
        }
    for (k = 0; k < n; k++) {
        double tol, w = int_of(r, d[k], &tol);
        int fok = f[k] == (GLfloat)d[k];
        if (r->type == GT_M && !fok && d[k] > 2147483647.0) fok = f[k] == -1.0f;
        if (!fok) {
            gls_say(e, 0, r->name, "[%u]: glGetFloatv and glGetDoublev differ", k);
            return 0;
        }
        if (r->type == GT_M) {
            int iok = d[k] > 2147483647.0 ? iv[k] == -1 || iv[k] == 2147483647 || iv[k] == (GLint)(GLuint)d[k]
                                          : iv[k] == (GLint)d[k];
            if (!iok) {
                gls_say(e, 0, r->name, "[%u]: glGetIntegerv %d", k, iv[k]);
                return 0;
            }
        } else if (r->type == GT_X && absd((double)iv[k] - w) > tol + 0.5) {
            /* GL 1.1 6.1.2 rounds a matrix's entries; Mesa (get.c
             * TYPE_MATRIX, FLOAT_TO_INT) maps them as colours: noted, not
             * judged here (test_gl_get.c judges gl/'s exactly) */
            struct gt_row rc = *r;
            double tc;
            rc.type = GT_C;
            if (absd((double)iv[k] - int_of(&rc, d[k], &tc)) > tc + 0.5) {
                gls_say(e, 0, r->name, "[%u]: glGetIntegerv %d for %d/1000", k, iv[k], (int)(d[k] * 1000.0));
                return 0;
            }
            if (!matrix_noted) {
                matrix_noted = 1;
                gls_note(e, "glGetIntegerv maps a matrix's entries as colours (GL 1.1 6.1.2 rounds them)");
            }
        } else if (absd((double)iv[k] - w) > tol + 0.5) {
            gls_say(e, 0, r->name, "[%u]: glGetIntegerv %d for %d/1000", k, iv[k], (int)(d[k] * 1000.0));
            return 0;
        }
        if (b[k] != (d[k] != 0.0 ? GL_TRUE : GL_FALSE)) {
            gls_say(e, 0, r->name, "[%u]: glGetBooleanv %u for %d/1000", k, b[k], (int)(d[k] * 1000.0));
            return 0;
        }
    }
    if (r->flags & GT_CAP) {
        GLboolean on = g->IsEnabled(r->pname);
        if ((err = g->GetError()) != GL_NO_ERROR || on != (d[0] != 0.0 ? GL_TRUE : GL_FALSE)) {
            gls_say(e, 0, r->name, "glIsEnabled %u (glGetError %x), glGetBooleanv %u", on, err, b[0]);
            return 0;
        }
    } else {
        (void)g->IsEnabled(r->pname);
        if ((err = g->GetError()) != GL_INVALID_ENUM) {
            gls_say(e, 0, r->name, "glIsEnabled of a name that is no enable: glGetError %x", err);
            return 0;
        }
    }
    /* the value */
    if (r->flags & GT_VAR) return 1;
    for (k = 0; k < n; k++) {
        double want = r->v[k < 4 ? k : 0];
        int ok;
        if (r->type == GT_X) want = (k % 5) == 0 ? 1.0 : 0.0;
        if (r->flags & GT_MIN) ok = d[k] >= want;
        else if (r->flags & GT_RANGE) ok = k == 0 ? d[0] > 0 && d[0] <= want : d[1] >= want && d[1] >= d[0];
        else if (r->flags & GT_GRAN) ok = d[0] >= 0;
        else if (r->flags & GT_ONES) ok = all_ones(e, r->pname, d[k]);
        else if (r->flags & GT_DRAW) {
            switch (r->pname) {
            case GL_VIEWPORT: case GL_SCISSOR_BOX:      /* scenes.c's reset: the whole drawable */
                want = k == 2 ? e->w : k == 3 ? e->h : 0;
                ok = d[k] == want;
                break;
            case GL_RED_BITS: ok = d[0] == e->rbits; break;
            case GL_GREEN_BITS: ok = d[0] == e->gbits; break;
            case GL_BLUE_BITS: ok = d[0] == e->bbits; break;
            case GL_ALPHA_BITS: ok = d[0] == e->abits; break;
            case GL_DEPTH_BITS: ok = d[0] == e->dbits; break;
            case GL_STENCIL_BITS: ok = d[0] == e->sbits; break;
            case GL_DRAW_BUFFER: case GL_READ_BUFFER: {
                /* 4.2.1, 4.3.2: the back buffer if there is one; a
                 * single-buffered drawable may still have one (an EGL
                 * pbuffer is drawn through its back buffer) */
                GLboolean db = GL_FALSE;
                g->GetBooleanv(GL_DOUBLEBUFFER, &db);
                ok = d[0] == GL_BACK || (!db && d[0] == GL_FRONT);
                break;
            }
            default: ok = d[k] >= 0; break;             /* GL_DOUBLEBUFFER, the accumulation bits */
            }
        } else ok = close_to(d[k], want);
        if (!ok) {
            gls_say(e, 0, r->name, "[%u]: %d/1000, GL's initial value %d/1000", k, (int)(d[k] * 1000.0),
                    (int)(want * 1000.0));
            return 0;
        }
    }
    return 1;
}

/* basic/get-all: every name of gettab.h. The scenes before it left GL's
 * initial state behind (scenes.c's reset and the packages' resets), but
 * for what GL gives no way back to (GT_VAR): those are judged by their
 * conversions only. */
/* the rows walked: every row of the version in force or of a named
 * extension row (ver 0), or the rows of version ver alone, in force by
 * the version (core14/get-all); the wrong ones returned */
static unsigned walk(struct gls *e, int ver, unsigned *n_right, unsigned *n_none)
{
    unsigned open[GO_COUNT], limits = 0, i, right = 0, wrong = 0, none = 0;
    for (i = 0; i < GO_COUNT; i++) open[i] = 0;
    matrix_noted = 0;
    for (i = 0; i < GT_ROWS; i++) {
        int r;
        if (ver) {
            if (gt_rows[i].ver != ver) continue;
        } else if (gt_rows[i].ver > e->core && !(gt_rows[i].ext && gls_has_ext(e, gt_rows[i].ext))) {
            continue;   /* a later version's name (gls.core), unless the extension row that also brings it is
                         * named (gettab.h GT_ROWEXT) */
        }
        r = one(e, &gt_rows[i], open, &limits);
        if (r > 0) right++;
        else if (r == 0) wrong++;
        else none++;
    }
    while (e->gl.GetError() != GL_NO_ERROR) { }
    for (i = 0; i < GO_COUNT; i++)
        if (open[i]) gls_note(e, "%u names not answered yet: %s", open[i], gt_owner_name[i]);
    if (limits) gls_note(e, "%u limits not reported (caps.c pending_limits[], rule 1)", limits);
    *n_right = right;
    *n_none = none;
    return wrong;
}

static void s_get_all(struct gls *e)
{
    unsigned right, none, wrong = walk(e, 0, &right, &none);
    gls_say(e, wrong == 0, e->core > 11 ? "every name of the version in force" : "every GL 1.1 name",
            "%u names: %u right, %u wrong, %u not answered", right + wrong + none, right, wrong, none);
}

/* core14/get-all (docs/history/plans/gl14-plan.md WP8): every glGet and
 * glIsEnabled name 1.4's tables add (gettab.h's rows of version 14),
 * answered by the version whether or not the extension rows that also
 * bring them are named (test_gl_scenes runs it with none,
 * GL_OPT_CORE_ONLY), each in every form at its initial value */
static void s_get14(struct gls *e)
{
    unsigned right, none, wrong, i, rows = 0;
    if (!gls_core(e, 14)) return;
    for (i = 0; i < GT_ROWS; i++) rows += gt_rows[i].ver == 14;
    wrong = walk(e, 14, &right, &none);
    gls_say(e, wrong == 0 && none == 0 && right == rows && rows > 0, "every name of GL 1.4's tables",
            "%u names: %u right, %u wrong, %u not answered", rows, right, wrong, none);
}

/* ------------------------------------------------------------ index (E1) */

static double get1(struct gls *e, GLenum p)
{
    GLdouble d[16];
    d[0] = SENT_D;
    e->gl.GetDoublev(p, d);
    return d[0];
}

/* glIndex, glClearIndex, glIndexMask and GL_INDEX_LOGIC_OP keep their state
 * in an RGBA context, glGet answers it, no error */
static void s_index_state(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLdouble dv = 7.5;
    GLint v = 0;
    GLfloat f = 0;
    g->Indexf(2.75f);
    g->GetFloatv(GL_CURRENT_INDEX, &f);
    g->GetIntegerv(GL_CURRENT_INDEX, &v);
    gls_say(e, f == 2.75f && v == 3, "glIndexf(2.75)", "glGetFloatv %d/100, glGetIntegerv %d", (int)(f * 100.0f), v);
    g->Indexi(12);
    gls_say(e, get1(e, GL_CURRENT_INDEX) == 12.0, "glIndexi(12)", "%d", (int)get1(e, GL_CURRENT_INDEX));
    g->Indexub(200);
    gls_say(e, get1(e, GL_CURRENT_INDEX) == 200.0, "glIndexub(200)", "%d", (int)get1(e, GL_CURRENT_INDEX));
    g->Indexdv(&dv);
    gls_say(e, get1(e, GL_CURRENT_INDEX) == 7.5, "glIndexdv(7.5)", "%d/10", (int)(get1(e, GL_CURRENT_INDEX) * 10));
    g->Begin(GL_POINTS);                /* a current value: allowed inside */
    g->Indexs(9);
    g->Vertex2f(0.5f, 0.5f);
    g->End();
    gls_say(e, get1(e, GL_CURRENT_INDEX) == 9.0, "glIndexs(9) in glBegin", "%d", (int)get1(e, GL_CURRENT_INDEX));
    g->ClearIndex(5.0f);
    gls_say(e, get1(e, GL_INDEX_CLEAR_VALUE) == 5.0, "glClearIndex(5)", "%d", (int)get1(e, GL_INDEX_CLEAR_VALUE));
    g->IndexMask(0x0fu);
    g->GetIntegerv(GL_INDEX_WRITEMASK, &v);
    gls_say(e, v == 15, "glIndexMask(15)", "%d", v);
    g->Enable(GL_INDEX_LOGIC_OP);
    gls_say(e, g->IsEnabled(GL_INDEX_LOGIC_OP) == GL_TRUE, "glEnable(GL_INDEX_LOGIC_OP)", "glIsEnabled");
    gls_expect_error(e, GL_NO_ERROR, "the index calls");
    g->GetIntegerv(GL_INDEX_BITS, &v);
    gls_say(e, v == 0, "GL_INDEX_BITS", "%d (an RGBA pixel format)", v);
    g->Begin(GL_POINTS);
    g->IndexMask(1u);
    g->End();
    gls_expect_error(e, GL_INVALID_OPERATION, "glIndexMask in glBegin");
}

/* the index state changes no RGBA picture: a clear and a quad under every
 * index setting, with the index array on in an array draw */
static void s_index_draw(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLshort idx[4] = { 3, 1, 4, 1 };
    static GLfloat pos[8];
    double c[4];
    GLubyte b[4];
    int x0 = e->w / 4, y0 = e->h / 4, x1 = 3 * e->w / 4, y1 = 3 * e->h / 4;
    g->Enable(GL_INDEX_LOGIC_OP);
    g->IndexMask(0u);
    g->ClearIndex(7.0f);
    gls_clear_to(e, 0, 64, 128, 255);
    gls_colour_of(2, c, b);
    gls_col(e, b);
    g->Begin(GL_QUADS);
    g->Indexf(3.0f);
    gls_vtx(e, x0, y0);
    g->Indexf(30.0f);
    gls_vtx(e, x1, y0);
    gls_vtx(e, x1, y1);
    g->Indexi(-4);
    gls_vtx(e, x0, y1);
    g->End();
    gls_m_rect(e, x0, y0, x1, y1, c);
    gls_check(e, "immediate");
    pos[0] = (GLfloat)x0; pos[1] = (GLfloat)y0; pos[2] = (GLfloat)x1; pos[3] = (GLfloat)y0;
    pos[4] = (GLfloat)x1; pos[5] = (GLfloat)y1; pos[6] = (GLfloat)x0; pos[7] = (GLfloat)y1;
    gls_clear_to(e, 128, 0, 64, 255);
    gls_colour_of(3, c, b);
    gls_col(e, b);
    g->IndexPointer(GL_SHORT, 0, idx);
    g->EnableClientState(GL_INDEX_ARRAY);
    g->VertexPointer(2, GL_FLOAT, 0, pos);
    g->EnableClientState(GL_VERTEX_ARRAY);
    g->DrawArrays(GL_QUADS, 0, 4);
    g->DisableClientState(GL_VERTEX_ARRAY);
    g->DisableClientState(GL_INDEX_ARRAY);
    gls_m_rect(e, x0, y0, x1, y1, c);
    gls_check(e, "index array");
    gls_expect_error(e, GL_NO_ERROR, "the draws");
}

/* ------------------------------------------------------------ accum (E2) */

static int accum_bits(struct gls *e)
{
    GLint r = 0, gg = 0, bb = 0, a = 0;
    e->gl.GetIntegerv(GL_ACCUM_RED_BITS, &r);
    e->gl.GetIntegerv(GL_ACCUM_GREEN_BITS, &gg);
    e->gl.GetIntegerv(GL_ACCUM_BLUE_BITS, &bb);
    e->gl.GetIntegerv(GL_ACCUM_ALPHA_BITS, &a);
    return r + gg + bb + a;
}

/* GL 1.1 4.2.4 without the buffer: glAccum is GL_INVALID_OPERATION; the
 * clear value is kept, clamped to [-1, 1] */
static void s_accum_none(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLenum ops[5] = { GL_ACCUM, GL_LOAD, GL_RETURN, GL_MULT, GL_ADD };
    GLfloat v[4] = { 0, 0, 0, 0 };
    int k, bits = accum_bits(e);
    g->ClearAccum(0.5f, -0.5f, 2.0f, -3.0f);
    g->GetFloatv(GL_ACCUM_CLEAR_VALUE, v);
    gls_say(e, v[0] == 0.5f && v[1] == -0.5f && v[2] == 1.0f && v[3] == -1.0f, "glClearAccum(0.5, -0.5, 2, -3)",
            "%d/100 %d/100 %d/100 %d/100", (int)(v[0] * 100), (int)(v[1] * 100), (int)(v[2] * 100), (int)(v[3] * 100));
    gls_expect_error(e, GL_NO_ERROR, "glClearAccum");
    if (bits) {                         /* not gl/'s pixel formats (E2): Mesa's may have the buffer */
        gls_note(e, "the pixel format has an accumulation buffer (%d bits): glAccum not judged", bits);
        return;
    }
    for (k = 0; k < 5; k++) {
        g->Accum(ops[k], 0.5f);
        gls_expect_error(e, GL_INVALID_OPERATION, "glAccum without the buffer");
    }
    g->Accum(GL_BLEND, 1.0f);
    gls_expect_error(e, GL_INVALID_ENUM, "glAccum(GL_BLEND)");
}

/* glClear(GL_ACCUM_BUFFER_BIT) without the buffer clears nothing, and the
 * other buffers named with it are cleared */
static void s_accum_clear(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    double c[4];
    GLubyte b[4];
    int x0 = e->w / 3, y0 = e->h / 3, x1 = 2 * e->w / 3, y1 = 2 * e->h / 3;
    if (accum_bits(e)) {
        gls_note(e, "the pixel format has an accumulation buffer: not judged");
        return;
    }
    gls_clear_to(e, 64, 0, 255, 255);
    gls_colour_of(4, c, b);
    gls_col(e, b);
    g->Rectf((GLfloat)x0, (GLfloat)y0, (GLfloat)x1, (GLfloat)y1);
    gls_m_rect(e, x0, y0, x1, y1, c);
    g->ClearAccum(1.0f, 1.0f, 1.0f, 1.0f);
    g->Clear(GL_ACCUM_BUFFER_BIT);
    gls_check(e, "the accumulation buffer alone");
    gls_expect_error(e, GL_NO_ERROR, "glClear(GL_ACCUM_BUFFER_BIT)");
    g->ClearColor(0.0f, 128 / 255.0f, 64 / 255.0f, 1.0f);
    g->Clear(GL_COLOR_BUFFER_BIT | GL_ACCUM_BUFFER_BIT);
    c[0] = 0.0; c[1] = 128 / 255.0; c[2] = 64 / 255.0; c[3] = 1.0;
    gls_m_fill(e, c);
    gls_check(e, "with the colour buffer");
    gls_expect_error(e, GL_NO_ERROR, "glClear(GL_COLOR_BUFFER_BIT | GL_ACCUM_BUFFER_BIT)");
}

const struct gls_scene gls_scenes_get[] = {
    { "basic", "get-all", s_get_all },
    { "core14", "get-all", s_get14 },  /* GL 1.4's group, here beside the walk it shares (scenes_core14.c) */
    { "index", "state", s_index_state },
    { "index", "draw", s_index_draw },
    { "accum", "none", s_accum_none },
    { "accum", "clear", s_accum_clear },
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial values */
void gls_reset_get(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    g->Indexf(1.0f);
    g->ClearIndex(0.0f);
    g->IndexMask(~0u);
    g->Disable(GL_INDEX_LOGIC_OP);
    g->ClearAccum(0.0f, 0.0f, 0.0f, 0.0f);
    g->DisableClientState(GL_INDEX_ARRAY);
}
