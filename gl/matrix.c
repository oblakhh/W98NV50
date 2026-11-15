/*
 * matrix.c - the matrix stacks (GL 1.1 2.10.2; docs/plans/opengl-plan.md
 * 4.5): MODELVIEW 32 deep, PROJECTION 2, TEXTURE 2 (GL 1.1's minimums,
 * caps.c). Matrices are column-major as GL gives them; every product is
 * top * M (2.10.2: "the current matrix is multiplied by M on the right").
 * The fixed-function vertex program gets them through ffmap.c.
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
    gl_mat_identity(&c->tex[0]);
    c->mv_n = c->proj_n = c->tex_n = 1;
}

struct gl_mat *gl_mat_top(struct gl_context *c)
{
    switch (c->matrix_mode) {
    case GL_PROJECTION: return &c->proj[c->proj_n - 1];
    case GL_TEXTURE: return &c->tex[c->tex_n - 1];
    default: return &c->mv[c->mv_n - 1];
    }
}

static void changed(struct gl_context *c)
{
    c->dirty |= GL_D_VSCONST;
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
    case GL_TEXTURE: n = &c->tex_n; max = GL_TEX_DEPTH; s = c->tex; break;
    default: n = &c->mv_n; max = GL_MV_DEPTH; s = c->mv; break;
    }
    if (*n >= max) {
        gl_error(c, GL_STACK_OVERFLOW);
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
    case GL_TEXTURE: n = &c->tex_n; break;
    default: n = &c->mv_n; break;
    }
    if (*n <= 1) {
        gl_error(c, GL_STACK_UNDERFLOW);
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
        gl_error(c, GL_INVALID_VALUE);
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
        gl_error(c, GL_INVALID_VALUE);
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
