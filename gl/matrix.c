/* SPDX-License-Identifier: MIT */
/*
 * matrix.c - the matrix stacks (GL 1.1 2.10.2;
 * docs/history/plans/opengl-plan.md 4.5): MODELVIEW 32 deep, PROJECTION 2,
 * TEXTURE 2 (GL 1.1's minimums, caps.c). Matrices are column-major as GL gives
 * them; every product is top * M (2.10.2: "the current matrix is multiplied by
 * M on the right"). The fixed-function vertex program gets them through
 * ffmap.c. A texture stack per unit (GL_ARB_multitexture: the active unit's),
 * applied to the unit's four coordinates since G21 (ffmap.c). The user clip planes
 * (2.11) are here too: glClipPlane takes the plane through the inverse of the
 * modelview matrix at the call. GL 1.3's transpose forms (2.10.2) load and
 * multiply a matrix given row by row; glGet answers the stacks' tops
 * transposed (get.c).
 */
#include "gl_int.h"

void gl_mat_identity(struct gl_mat *m)
{
    memset(m, 0, sizeof *m);
    m->m[0] = m->m[5] = m->m[10] = m->m[15] = 1.0f;
}

void gl_mat_mul(struct gl_mat *r, const struct gl_mat *a, const struct gl_mat *b)
{
    struct gl_mat t;
    int i, j, k;
    for (j = 0; j < 4; j++)             /* column of the result */
        for (i = 0; i < 4; i++) {       /* row */
            GLfloat s = 0.0f;
            for (k = 0; k < 4; k++) s += a->m[k * 4 + i] * b->m[j * 4 + k];
            t.m[j * 4 + i] = s;
        }
    *r = t;
}

void gl_matrix_init(struct gl_context *c)
{
    c->matrix_mode = GL_MODELVIEW;
    gl_mat_identity(&c->mv[0]);
    gl_mat_identity(&c->proj[0]);
    {
        u32 u;
        for (u = 0; u < GL_TEX_UNITS; u++) {
            gl_mat_identity(&c->tex[u][0]);
            c->tex_n[u] = 1;
        }
    }
    c->mv_n = c->proj_n = 1;
}

struct gl_mat *gl_mat_top(struct gl_context *c)
{
    switch (c->matrix_mode) {
    case GL_PROJECTION: return &c->proj[c->proj_n - 1];
    case GL_TEXTURE: return &c->tex[c->active_unit][c->tex_n[c->active_unit] - 1];   /* the active unit's */
    default: return &c->mv[c->mv_n - 1];
    }
}

static void changed(struct gl_context *c)
{
    c->dirty |= GL_D_VSCONST;
    /* a texture matrix is in the keys when it is not the identity, and
     * projects when it makes a q (ffmap.c) */
    if (c->matrix_mode == GL_TEXTURE) c->dirty |= GL_D_PROG;
}

/* top = top * m */
static void mult(struct gl_context *c, const struct gl_mat *m)
{
    struct gl_mat *t = gl_mat_top(c);
    gl_mat_mul(t, t, m);
    changed(c);
}

void gli_MatrixMode(struct gl_context *c, GLenum mode)
{
    GL_OUTSIDE(c);
    if (mode != GL_MODELVIEW && mode != GL_PROJECTION && mode != GL_TEXTURE) {
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
    c->matrix_mode = mode;
}

void gli_LoadIdentity(struct gl_context *c)
{
    GL_OUTSIDE(c);
    gl_mat_identity(gl_mat_top(c));
    changed(c);
}

void gli_LoadMatrixf(struct gl_context *c, const GLfloat *m)
{
    GL_OUTSIDE(c);
    if (!m) return;
    memcpy(gl_mat_top(c)->m, m, sizeof(GLfloat) * 16);
    changed(c);
}

void gli_MultMatrixf(struct gl_context *c, const GLfloat *m)
{
    struct gl_mat t;
    GL_OUTSIDE(c);
    if (!m) return;
    memcpy(t.m, m, sizeof t.m);
    mult(c, &t);
}

void gli_PushMatrix(struct gl_context *c)
{
    u32 *n, max;
    struct gl_mat *s;
    GL_OUTSIDE(c);
    switch (c->matrix_mode) {
    case GL_PROJECTION: n = &c->proj_n; max = GL_PROJ_DEPTH; s = c->proj; break;
    case GL_TEXTURE: n = &c->tex_n[c->active_unit]; max = GL_TEX_DEPTH; s = c->tex[c->active_unit]; break;
    default: n = &c->mv_n; max = GL_MV_DEPTH; s = c->mv; break;
    }
    if (*n >= max) {
        gl_error_why(c, GL_STACK_OVERFLOW, "matrix mode %x, depth %u", c->matrix_mode, *n);
        return;
    }
    s[*n] = s[*n - 1];
    (*n)++;
}

void gli_PopMatrix(struct gl_context *c)
{
    u32 *n;
    GL_OUTSIDE(c);
    switch (c->matrix_mode) {
    case GL_PROJECTION: n = &c->proj_n; break;
    case GL_TEXTURE: n = &c->tex_n[c->active_unit]; break;
    default: n = &c->mv_n; break;
    }
    if (*n <= 1) {
        gl_error_why(c, GL_STACK_UNDERFLOW, "matrix mode %x, depth %u", c->matrix_mode, *n);
        return;
    }
    (*n)--;
    changed(c);
}

void gli_Translatef(struct gl_context *c, GLfloat x, GLfloat y, GLfloat z)
{
    struct gl_mat t;
    GL_OUTSIDE(c);
    gl_mat_identity(&t);
    t.m[12] = x;
    t.m[13] = y;
    t.m[14] = z;
    mult(c, &t);
}

void gli_Scalef(struct gl_context *c, GLfloat x, GLfloat y, GLfloat z)
{
    struct gl_mat t;
    GL_OUTSIDE(c);
    gl_mat_identity(&t);
    t.m[0] = x;
    t.m[5] = y;
    t.m[10] = z;
    mult(c, &t);
}

/* 2.10.2: rotation by angle degrees about (x, y, z), counter-clockwise
 * looking down the axis towards the origin, the axis normalised */
void gli_Rotatef(struct gl_context *c, GLfloat angle, GLfloat x, GLfloat y, GLfloat z)
{
    struct gl_mat t;
    GLfloat len, s, co, k;
    GL_OUTSIDE(c);
    len = gl_sqrtf(x * x + y * y + z * z);
    if (len == 0.0f) return;            /* no axis: GL leaves it undefined; nothing */
    x /= len;
    y /= len;
    z /= len;
    gl_sincos(angle * (3.14159265358979323846f / 180.0f), &s, &co);
    k = 1.0f - co;
    gl_mat_identity(&t);
    t.m[0] = x * x * k + co;
    t.m[1] = y * x * k + z * s;
    t.m[2] = x * z * k - y * s;
    t.m[4] = x * y * k - z * s;
    t.m[5] = y * y * k + co;
    t.m[6] = y * z * k + x * s;
    t.m[8] = x * z * k + y * s;
    t.m[9] = y * z * k - x * s;
    t.m[10] = z * z * k + co;
    mult(c, &t);
}

void gli_Ortho(struct gl_context *c, GLdouble l, GLdouble r, GLdouble b, GLdouble t, GLdouble n, GLdouble f)
{
    struct gl_mat m;
    GL_OUTSIDE(c);
    if (l == r || b == t || n == f) {
        gl_error_why(c, GL_INVALID_VALUE, "l %f, r %f, b %f, t %f, n %f, f %f", l, r, b, t, n, f);
        return;
    }
    gl_mat_identity(&m);
    m.m[0] = (GLfloat)(2.0 / (r - l));
    m.m[5] = (GLfloat)(2.0 / (t - b));
    m.m[10] = (GLfloat)(-2.0 / (f - n));
    m.m[12] = (GLfloat)(-(r + l) / (r - l));
    m.m[13] = (GLfloat)(-(t + b) / (t - b));
    m.m[14] = (GLfloat)(-(f + n) / (f - n));
    mult(c, &m);
}

void gli_Frustum(struct gl_context *c, GLdouble l, GLdouble r, GLdouble b, GLdouble t, GLdouble n, GLdouble f)
{
    struct gl_mat m;
    GL_OUTSIDE(c);
    if (n <= 0.0 || f <= 0.0 || l == r || b == t || n == f) {
        gl_error_why(c, GL_INVALID_VALUE, "l %f, r %f, b %f, t %f, n %f, f %f", l, r, b, t, n, f);
        return;
    }
    memset(&m, 0, sizeof m);
    m.m[0] = (GLfloat)(2.0 * n / (r - l));
    m.m[5] = (GLfloat)(2.0 * n / (t - b));
    m.m[8] = (GLfloat)((r + l) / (r - l));
    m.m[9] = (GLfloat)((t + b) / (t - b));
    m.m[10] = (GLfloat)(-(f + n) / (f - n));
    m.m[11] = -1.0f;
    m.m[14] = (GLfloat)(-2.0 * f * n / (f - n));
    mult(c, &m);
}

/* ------------------------------------------------------------ the inverse, clip planes */

/* the inverse by cofactors in doubles (the plane equations of 2.11 go
 * through it once a call) */
int gl_mat_invert(struct gl_mat *r, const struct gl_mat *mf)
{
    GLdouble m[16], inv[16], det;
    int i;
    for (i = 0; i < 16; i++) m[i] = mf->m[i];
    inv[0] = m[5] * m[10] * m[15] - m[5] * m[11] * m[14] - m[9] * m[6] * m[15] + m[9] * m[7] * m[14] +
             m[13] * m[6] * m[11] - m[13] * m[7] * m[10];
    inv[4] = -m[4] * m[10] * m[15] + m[4] * m[11] * m[14] + m[8] * m[6] * m[15] - m[8] * m[7] * m[14] -
             m[12] * m[6] * m[11] + m[12] * m[7] * m[10];
    inv[8] = m[4] * m[9] * m[15] - m[4] * m[11] * m[13] - m[8] * m[5] * m[15] + m[8] * m[7] * m[13] +
             m[12] * m[5] * m[11] - m[12] * m[7] * m[9];
    inv[12] = -m[4] * m[9] * m[14] + m[4] * m[10] * m[13] + m[8] * m[5] * m[14] - m[8] * m[6] * m[13] -
              m[12] * m[5] * m[10] + m[12] * m[6] * m[9];
    inv[1] = -m[1] * m[10] * m[15] + m[1] * m[11] * m[14] + m[9] * m[2] * m[15] - m[9] * m[3] * m[14] -
             m[13] * m[2] * m[11] + m[13] * m[3] * m[10];
    inv[5] = m[0] * m[10] * m[15] - m[0] * m[11] * m[14] - m[8] * m[2] * m[15] + m[8] * m[3] * m[14] +
             m[12] * m[2] * m[11] - m[12] * m[3] * m[10];
    inv[9] = -m[0] * m[9] * m[15] + m[0] * m[11] * m[13] + m[8] * m[1] * m[15] - m[8] * m[3] * m[13] -
             m[12] * m[1] * m[11] + m[12] * m[3] * m[9];
    inv[13] = m[0] * m[9] * m[14] - m[0] * m[10] * m[13] - m[8] * m[1] * m[14] + m[8] * m[2] * m[13] +
              m[12] * m[1] * m[10] - m[12] * m[2] * m[9];
    inv[2] = m[1] * m[6] * m[15] - m[1] * m[7] * m[14] - m[5] * m[2] * m[15] + m[5] * m[3] * m[14] +
             m[13] * m[2] * m[7] - m[13] * m[3] * m[6];
    inv[6] = -m[0] * m[6] * m[15] + m[0] * m[7] * m[14] + m[4] * m[2] * m[15] - m[4] * m[3] * m[14] -
             m[12] * m[2] * m[7] + m[12] * m[3] * m[6];
    inv[10] = m[0] * m[5] * m[15] - m[0] * m[7] * m[13] - m[4] * m[1] * m[15] + m[4] * m[3] * m[13] +
              m[12] * m[1] * m[7] - m[12] * m[3] * m[5];
    inv[14] = -m[0] * m[5] * m[14] + m[0] * m[6] * m[13] + m[4] * m[1] * m[14] - m[4] * m[2] * m[13] -
              m[12] * m[1] * m[6] + m[12] * m[2] * m[5];
    inv[3] = -m[1] * m[6] * m[11] + m[1] * m[7] * m[10] + m[5] * m[2] * m[11] - m[5] * m[3] * m[10] -
             m[9] * m[2] * m[7] + m[9] * m[3] * m[6];
    inv[7] = m[0] * m[6] * m[11] - m[0] * m[7] * m[10] - m[4] * m[2] * m[11] + m[4] * m[3] * m[10] +
             m[8] * m[2] * m[7] - m[8] * m[3] * m[6];
    inv[11] = -m[0] * m[5] * m[11] + m[0] * m[7] * m[9] + m[4] * m[1] * m[11] - m[4] * m[3] * m[9] -
              m[8] * m[1] * m[7] + m[8] * m[3] * m[5];
    inv[15] = m[0] * m[5] * m[10] - m[0] * m[6] * m[9] - m[4] * m[1] * m[10] + m[4] * m[2] * m[9] +
              m[8] * m[1] * m[6] - m[8] * m[2] * m[5];
    det = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
    if (det == 0.0) {
        memset(r, 0, sizeof *r);
        return 1;
    }
    det = 1.0 / det;
    for (i = 0; i < 16; i++) r->m[i] = (GLfloat)(inv[i] * det);
    return 0;
}

/* 2.11: the plane (p1 p2 p3 p4) is kept in eye coordinates as
 * (p1 p2 p3 p4) M^-1, M the modelview matrix when glClipPlane is called;
 * a point is inside where (p'1 p'2 p'3 p'4) . (xe ye ze we) >= 0 */
void gli_ClipPlane(struct gl_context *c, GLenum plane, const GLdouble *eq)
{
    struct gl_mat inv;
    u32 k, j;
    GL_OUTSIDE(c);
    if (plane < GL_CLIP_PLANE0 || plane >= GL_CLIP_PLANE0 + GL_CLIP_PLANES) {
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
    if (!eq) return;
    k = plane - GL_CLIP_PLANE0;
    gl_mat_invert(&inv, &c->mv[c->mv_n - 1]);   /* a singular modelview: a plane of zeros, which keeps everything */
    for (j = 0; j < 4; j++)                  /* component j: the plane times column j of M^-1 */
        c->st.clip[k][j] = (GLfloat)(eq[0] * inv.m[j * 4 + 0] + eq[1] * inv.m[j * 4 + 1] + eq[2] * inv.m[j * 4 + 2] +
                                     eq[3] * inv.m[j * 4 + 3]);
    c->dirty |= GL_D_VSCONST;
}

void gli_GetClipPlane(struct gl_context *c, GLenum plane, GLdouble *eq)
{
    u32 j;
    GL_OUTSIDE(c);
    if (plane < GL_CLIP_PLANE0 || plane >= GL_CLIP_PLANE0 + GL_CLIP_PLANES) {
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
    if (!eq) return;
    for (j = 0; j < 4; j++) eq[j] = c->st.clip[plane - GL_CLIP_PLANE0][j];
}

/* ------------------------------------------------------------ GL 1.3's transpose matrices */

/* glLoadTransposeMatrixf, glMultTransposeMatrixf (GL 1.3 2.10.2: "the
 * same as LoadMatrix and MultMatrix with the matrix transposed"; the d
 * forms derive from them through a float copy, docs/history/plans/gl13-plan.md
 * WP6). m is given row by row: element (i, j) at m[i * 4 + j], kept
 * column by column as every matrix here. Compiled into lists as
 * themselves (gl_list.in: fixed m:16) */
static void transpose(struct gl_mat *t, const GLfloat *m)
{
    int i, j;
    for (i = 0; i < 4; i++)
        for (j = 0; j < 4; j++) t->m[j * 4 + i] = m[i * 4 + j];
}

void gli_LoadTransposeMatrixf(struct gl_context *c, const GLfloat *m)
{
    GL_OUTSIDE(c);
    if (!m) return;
    transpose(gl_mat_top(c), m);
    changed(c);
}

void gli_MultTransposeMatrixf(struct gl_context *c, const GLfloat *m)
{
    struct gl_mat t;
    GL_OUTSIDE(c);
    if (!m) return;
    transpose(&t, m);
    mult(c, &t);
}
