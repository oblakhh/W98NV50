/* SPDX-License-Identifier: MIT */
/* test_gl_util.c - gl/util.c: the log formatter, the float maths without
 * libm against libm, GL's integer-to-float conversions (table 2.6). */
#include "gltest.h"
#include <math.h>

int main(void)
{
    char b[64];
    u32 i, n;
    double worst_sqrt = 0, worst_sin = 0;
    n = gl_fmt(b, sizeof b, "%d %u %x %s %c %05u %3d|%f", -42, 7u, 0xbeefu, "gl", 'Z', 42u, 5, 2.5);
    CHECKF(!strcmp(b, "-42 7 beef gl Z 00042   5|2.500"), "%s", b);
    CHECK(n == strlen(b));
    gl_fmt(b, sizeof b, "%d", (int)0x80000000u);
    CHECKF(!strcmp(b, "-2147483648"), "%s", b);
    n = gl_fmt(b, 6, "%s", "truncated");
    CHECK(n == 9 && !strcmp(b, "trunc"));
    gl_fmt(b, sizeof b, "%f %f", -0.0005, 1.9996);
    CHECKF(!strcmp(b, "-0.001 2.000") || !strcmp(b, "0.001 2.000") || !strcmp(b, "-0.000 2.000"), "%s", b);
    /* square root: relative error below 1e-6 from 1e-30 to 1e30 */
    for (i = 0; i < 20000; i++) {
        float x = (float)pow(10.0, -30.0 + 60.0 * i / 20000.0), r = gl_sqrtf(x);
        double e = fabs(r - sqrt(x)) / sqrt(x);
        if (e > worst_sqrt) worst_sqrt = e;
    }
    CHECKF(worst_sqrt < 1e-6, "sqrt worst %g", worst_sqrt);
    CHECK(gl_sqrtf(0.0f) == 0.0f && gl_sqrtf(-1.0f) == 0.0f && gl_sqrtf(4.0f) == 2.0f);
    /* sine and cosine within 1e-6 from -1000 to 1000 radians; the exact angles */
    for (i = 0; i <= 200000; i++) {
        float a = -1000.0f + 2000.0f * (float)i / 200000.0f, s, c;
        double es, ec;
        gl_sincos(a, &s, &c);
        es = fabs(s - sin(a));
        ec = fabs(c - cos(a));
        if (es > worst_sin) worst_sin = es;
        if (ec > worst_sin) worst_sin = ec;
    }
    CHECKF(worst_sin < 1e-6, "sin/cos worst %g", worst_sin);
    {
        float s, c;
        gl_sincos(90.0f * 3.14159265358979323846f / 180.0f, &s, &c);
        CHECKF(fabs(s - 1.0) < 1e-7 && fabs(c) < 1e-7, "90: %g %g", s, c);
        gl_sincos(0.0f, &s, &c);
        CHECK(s == 0.0f && c == 1.0f);
    }
    /* x^y (G21: the spot factors of directional lights): relative error
     * below 1e-6 for x in (0, 4], y in [0, 128] where the result is a
     * normal float; 0^0 = 1, 0^y = 0 */
    {
        double worst_pow = 0;
        u32 j;
        for (i = 1; i <= 400; i++)
            for (j = 0; j <= 256; j++) {
                float x = 4.0f * (float)i / 400.0f, y = 0.5f * (float)j, r = gl_powf(x, y);
                double w = pow(x, y), e;
                if (w < 1e-37 || w > 1e37) continue;
                e = fabs(r - w) / w;
                if (e > worst_pow) worst_pow = e;
            }
        CHECKF(worst_pow < 1e-6, "pow worst %g", worst_pow);
        CHECK(gl_powf(0.0f, 0.0f) == 1.0f && gl_powf(0.0f, 3.0f) == 0.0f && gl_powf(0.25f, 0.0f) == 1.0f);
        CHECK(gl_powf(1e-30f, 128.0f) == 0.0f && gl_powf(0.5f, 1.0f) == 0.5f);
    }
    /* table 2.6 */
    CHECK(GL_NUB(255) == 1.0f && GL_NUB(0) == 0.0f);
    CHECK(GL_NB(127) == 1.0f && GL_NB(-128) == -1.0f);
    CHECK(GL_NS(32767) == 1.0f && GL_NS(-32768) == -1.0f && GL_NUS(65535) == 1.0f);
    CHECK(GL_NI(2147483647) == 1.0f && GL_NUI(4294967295u) == 1.0f);
    CHECK(gl_ubyte(0.5f) == 128 && gl_ubyte(2.0f) == 255 && gl_ubyte(-1.0f) == 0 && gl_ubyte(1.0f / 255.0f) == 1);
    return done("test_gl_util");
}
