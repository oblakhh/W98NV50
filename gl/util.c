/* SPDX-License-Identifier: MIT */
/*
 * util.c - logging, memory, errors and float maths for gl/ (gl_int.h).
 *
 * The ICD runs without a C runtime (docs/history/plans/opengl-plan.md 4.1: the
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

/* records e; 1 when this is the entry's first error of the process, which
 * the caller logs (its name and the error's in *name, *what) */
static int error_record(struct gl_context *c, GLenum e, const char **name, const char **what)
{
    u32 n = gl_entry_cur;
    if (c && c->error == GL_NO_ERROR) c->error = e;
    if (n >= GL_E_COUNT + GL_X_COUNT || gl_scr.err_logged[n]) return 0;
    gl_scr.err_logged[n] = 1;
    *name = n < GL_E_COUNT ? gl_entry_names[n] : gl_ext_names[n - GL_E_COUNT];
    *what = e == GL_INVALID_ENUM ? "GL_INVALID_ENUM" : e == GL_INVALID_VALUE ? "GL_INVALID_VALUE"
          : e == GL_INVALID_OPERATION ? "GL_INVALID_OPERATION" : e == GL_STACK_OVERFLOW ? "GL_STACK_OVERFLOW"
          : e == GL_STACK_UNDERFLOW ? "GL_STACK_UNDERFLOW" : e == GL_OUT_OF_MEMORY ? "GL_OUT_OF_MEMORY" : "?";
    return 1;
}

void gl_error(struct gl_context *c, GLenum e)
{
    const char *name, *what;
    if (error_record(c, e, &name, &what)) gl_log("%s: GL error %x (%s); the first from this entry", name, e, what);
}

void gl_error_enum(struct gl_context *c, GLenum a, GLenum b)
{
    const char *name, *what;
    if (error_record(c, GL_INVALID_ENUM, &name, &what))
        gl_log("%s: GL error %x (%s) for %x, %x; the first from this entry", name, GL_INVALID_ENUM, what, a, b);
}

void gl_error_why(struct gl_context *c, GLenum e, const char *fmt, ...)
{
    const char *name, *what;
    char why[160];
    va_list ap;
    if (!error_record(c, e, &name, &what)) return;
    va_start(ap, fmt);
    gl_vfmt(why, sizeof why, fmt, ap);
    va_end(ap);
    gl_log("%s: GL error %x (%s): %s; the first from this entry", name, e, what, why);
}

/* An entry gl/ does not implement (4.7): GL_INVALID_OPERATION, and its
 * name in the log once per process, so a program that needs more says so. */
void gl_stub_hit(u32 e)
{
    if (gl_cur && gl_cur->error == GL_NO_ERROR) gl_cur->error = GL_INVALID_OPERATION;  /* its own line below */
    if (e < GL_E_COUNT + GL_X_COUNT && !gl_scr.stub_logged[e]) {   /* an extension entry: GL_E_COUNT + GL_X_* */
        gl_scr.stub_logged[e] = 1;
        gl_log("%s not implemented", e < GL_E_COUNT ? gl_entry_names[e] : gl_ext_names[e - GL_E_COUNT]);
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

/* x^y = e^(y ln x) in doubles: ln of the mantissa m in [1, 2) by the
 * series of 2 atanh((m - 1) / (m + 1)) (error below 1e-12), e^t by t = k
 * ln 2 + r with |r| <= ln 2 / 2 and Taylor to r^13; the lighting
 * constants a spot exponent or a cutoff make (ffmap.c) */
GLfloat gl_powf(GLfloat xf, GLfloat yf)
{
    const double ln2 = 0.69314718055994530942;
    union { double d; u64 u; } b;
    double x = xf, y = yf, z, z2, ln, t, r, e, term;
    int ex, k, i;
    if (y == 0.0) return 1.0f;
    if (!(x > 0.0)) return 0.0f;
    b.d = x;
    ex = (int)((b.u >> 52) & 0x7ffu) - 1023;
    b.u = (b.u & ~((u64)0x7ffu << 52)) | ((u64)1023u << 52);   /* the mantissa in [1, 2) */
    z = (b.d - 1.0) / (b.d + 1.0);
    z2 = z * z;
    ln = 0.0;
    term = z;
    for (i = 1; i <= 23; i += 2) {
        ln += term / i;
        term *= z2;
    }
    t = y * (2.0 * ln + ex * ln2);
    if (t < -110.0) return 0.0f;    /* below the smallest float */
    if (t > 89.0) return 3.4e38f;   /* above the largest */
    k = (int)(t / ln2 + (t < 0 ? -0.5 : 0.5));
    r = t - k * ln2;
    e = 1.0;
    term = 1.0;
    for (i = 1; i <= 13; i++) {
        term *= r / i;
        e += term;
    }
    b.u = (u64)(k + 1023) << 52;    /* 2^k: |k| < 160, a normal double */
    return (GLfloat)(e * b.d);
}
