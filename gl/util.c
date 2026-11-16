/*
 * util.c - logging, memory, errors and float maths for gl/ (gl_int.h).
 *
 * The ICD runs without a C runtime (docs/plans/opengl-plan.md 4.1: the
 * HAL's crt.c pieces only), so gl/ formats its own log lines and has its
 * own square root and sine. The maths is checked against libm in
 * gl/tests/test_gl_util.c.
 */
#include "gl_int.h"

/* ------------------------------------------------------------ formatting */

static void put(char *out, u32 size, u32 *n, char ch)
{
    if (*n + 1 < size) out[*n] = ch;
    (*n)++;
}

static void put_num(char *out, u32 size, u32 *n, u32 v, u32 base, u32 width, int zero, int neg)
{
    char tmp[16];
    u32 k = 0;
    do {
        u32 d = v % base;
        tmp[k++] = (char)(d < 10 ? '0' + d : 'a' + d - 10);
        v /= base;
    } while (v && k < sizeof tmp);
    if (neg) {
        if (zero) put(out, size, n, '-');
        width = width ? width - 1 : 0;
    }
    while (width > k) {
        put(out, size, n, zero ? '0' : ' ');
        width--;
    }
    if (neg && !zero) put(out, size, n, '-');
    while (k) put(out, size, n, tmp[--k]);
}

u32 gl_vfmt(char *out, u32 size, const char *fmt, va_list ap)
{
    u32 n = 0;
    for (; *fmt; fmt++) {
        u32 width = 0;
        int zero = 0;
        if (*fmt != '%') {
            put(out, size, &n, *fmt);
            continue;
        }
        fmt++;
        if (*fmt == '0') { zero = 1; fmt++; }
        while (*fmt >= '0' && *fmt <= '9') width = width * 10 + (u32)(*fmt++ - '0');
        while (*fmt == 'l') fmt++;
        switch (*fmt) {
        case 'd': {
            int v = va_arg(ap, int);
            put_num(out, size, &n, v < 0 ? (u32)(-(v + 1)) + 1u : (u32)v, 10, width, zero, v < 0);
            break;
        }
        case 'u': put_num(out, size, &n, va_arg(ap, unsigned), 10, width, zero, 0); break;
        case 'x': put_num(out, size, &n, va_arg(ap, unsigned), 16, width, zero, 0); break;
        case 'c': put(out, size, &n, (char)va_arg(ap, int)); break;
        case 's': {
            const char *s = va_arg(ap, const char *);
            if (!s) s = "(null)";
            while (*s) put(out, size, &n, *s++);
            break;
        }
        case 'f': {                 /* three decimals, enough for a log line */
            double v = va_arg(ap, double);
            u32 ip, fp;
            int neg = v < 0;
            if (neg) v = -v;
            if (v > 4e9) v = 4e9;
            ip = (u32)v;
            fp = (u32)((v - (double)ip) * 1000.0 + 0.5);
            if (fp >= 1000) { ip++; fp -= 1000; }
            put_num(out, size, &n, ip, 10, 0, 0, neg);
            put(out, size, &n, '.');
            put_num(out, size, &n, fp, 10, 3, 1, 0);
            break;
        }
        case '%': put(out, size, &n, '%'); break;
        default: put(out, size, &n, '?'); break;
        }
    }
    if (size) out[n < size ? n : size - 1] = 0;
    return n;
}

u32 gl_fmt(char *out, u32 size, const char *fmt, ...)
{
    va_list ap;
    u32 n;
    va_start(ap, fmt);
    n = gl_vfmt(out, size, fmt, ap);
    va_end(ap);
    return n;
}

void gl_log(const char *fmt, ...)
{
    char line[256];
    va_list ap;
    line[0] = 'g'; line[1] = 'l'; line[2] = ':'; line[3] = ' ';
    va_start(ap, fmt);
    gl_vfmt(line + 4, sizeof line - 4, fmt, ap);
    va_end(ap);
    if (gl_scr.os.log) gl_scr.os.log(gl_scr.os.ctx, line);
}

/* ------------------------------------------------------------ memory */

void *gl_alloc(u32 bytes)
{
    return gl_scr.os.mem_alloc ? gl_scr.os.mem_alloc(gl_scr.os.ctx, bytes) : NULL;
}

void gl_free(void *p)
{
    if (p && gl_scr.os.mem_free) gl_scr.os.mem_free(gl_scr.os.ctx, p);
}

/* ------------------------------------------------------------ errors */

/* GL keeps the first error until glGetError reads it (2.5) */
u32 gl_entry_cur;

static void error_log(struct gl_context *c, GLenum e, int with, GLenum a, GLenum b)
{
    u32 n = gl_entry_cur;
    const char *name, *what;
    if (c && c->error == GL_NO_ERROR) c->error = e;
    if (n >= GL_E_COUNT + GL_X_COUNT || gl_scr.err_logged[n]) return;
    gl_scr.err_logged[n] = 1;
    name = n < GL_E_COUNT ? gl_entry_names[n] : gl_ext_names[n - GL_E_COUNT];
    what = e == GL_INVALID_ENUM ? "GL_INVALID_ENUM" : e == GL_INVALID_VALUE ? "GL_INVALID_VALUE"
         : e == GL_INVALID_OPERATION ? "GL_INVALID_OPERATION" : e == GL_STACK_OVERFLOW ? "GL_STACK_OVERFLOW"
         : e == GL_STACK_UNDERFLOW ? "GL_STACK_UNDERFLOW" : e == GL_OUT_OF_MEMORY ? "GL_OUT_OF_MEMORY" : "?";
    if (with) gl_log("%s: GL error %x (%s) for %x, %x; the first from this entry", name, e, what, a, b);
    else gl_log("%s: GL error %x (%s); the first from this entry", name, e, what);
}

void gl_error(struct gl_context *c, GLenum e)
{
    error_log(c, e, 0, 0, 0);
}

void gl_error_enum(struct gl_context *c, GLenum a, GLenum b)
{
    error_log(c, GL_INVALID_ENUM, 1, a, b);
}

/* An entry gl/ does not implement (4.7): GL_INVALID_OPERATION, and its
 * name in the log once per process, so a program that needs more says so. */
void gl_stub_hit(enum gl_entry e)
{
    if (gl_cur && gl_cur->error == GL_NO_ERROR) gl_cur->error = GL_INVALID_OPERATION;  /* its own line below */
    if ((u32)e < GL_E_COUNT && !gl_scr.stub_logged[e]) {
        gl_scr.stub_logged[e] = 1;
        gl_log("%s not implemented", gl_entry_names[e]);
    }
}

/* ------------------------------------------------------------ maths */

GLfloat gl_sqrtf(GLfloat x)
{
    union { GLfloat f; u32 u; } v;
    GLfloat y;
    int i;
    if (!(x > 0.0f)) return 0.0f;
    if (x > 3.4e38f) return x;
    v.f = x;
    v.u = (v.u >> 1) + 0x1fc00000u;  /* a first guess within a few per cent */
    y = v.f;
    for (i = 0; i < 4; i++) y = 0.5f * (y + x / y);
    return y;
}

/* sin and cos of rad by reduction to [-pi/4, pi/4] and Taylor series to
 * x^13 (error below 2e-8 there); double inside, so the reduction of angles
 * up to some thousand radians stays exact enough for glRotate */
void gl_sincos(GLfloat rad, GLfloat *s, GLfloat *c)
{
    const double pio2 = 1.57079632679489661923;
    double x = rad, k, x2, sn, cs;
    long q;
    k = x / pio2;
    k = k < 0 ? k - 0.5 : k + 0.5;
    q = (long)k;
    x -= (double)q * pio2;
    x2 = x * x;
    sn = x * (1 - x2 / 6 * (1 - x2 / 20 * (1 - x2 / 42 * (1 - x2 / 72 * (1 - x2 / 110 * (1 - x2 / 156))))));
    cs = 1 - x2 / 2 * (1 - x2 / 12 * (1 - x2 / 30 * (1 - x2 / 56 * (1 - x2 / 90 * (1 - x2 / 132)))));
    switch (q & 3) {
    case 0: *s = (GLfloat)sn; *c = (GLfloat)cs; break;
    case 1: *s = (GLfloat)cs; *c = (GLfloat)-sn; break;
    case 2: *s = (GLfloat)-sn; *c = (GLfloat)-cs; break;
    default: *s = (GLfloat)-cs; *c = (GLfloat)sn; break;
    }
}
