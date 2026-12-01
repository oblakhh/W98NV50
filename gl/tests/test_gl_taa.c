/* SPDX-License-Identifier: MIT */
/* test_gl_taa.c - transparency antialiasing in gl/ (docs/plans/transparency-aa-plan.md
 * TA3, hwstate.c gl_hw_taa) over the fake channel: the methods each state
 * sends, ALPHA_TEST_ENABLE and MULTISAMPLE_CTRL written from one decision:
 * the switch off (gl_os.taa answering 0), forced 4x with GL_GEQUAL 0.5 and
 * blending off (alpha to coverage, the test replaced, or kept by the
 * variant), the reference band's ends, blending on, GL_LESS, reference 0,
 * at 1x, a pixel format's samples with GL_MULTISAMPLE off and on, the
 * application's own alpha to coverage, glBitmap and glDrawPixels (meta
 * quads: the test as set, no alpha to coverage), a later draw without the
 * test (MULTISAMPLE_CTRL 0), gl_os.taa changing between batches, and what
 * glIsEnabled and glGet answer (the application's state). */
#include "gltest.h"
#include "msaa.h"

static void draw1(void)
{
    G(Begin)(GL_TRIANGLES);
    G(Vertex2f)(-1.0f, -1.0f);
    G(Vertex2f)(1.0f, -1.0f);
    G(Vertex2f)(-1.0f, 1.0f);
    G(End)();
    G(Flush)();
}

static u32 M(u32 mthd)
{
    return F.last[NV50_SUBCH_3D][mthd / 4];
}

/* the value of the last `mthd` before log index `before`; def: none */
static u32 log_last(u32 mthd, u32 before, u32 def)
{
    u32 i, v = def;
    for (i = 0; i < before && i < F.nlog; i++)
        if (F.log[i].subc == NV50_SUBCH_3D && F.log[i].mthd == mthd) v = F.log[i].val;
    return v;
}

static u32 log_find(u32 mthd, u32 from)
{
    u32 i;
    for (i = from; i < F.nlog; i++)
        if (F.log[i].subc == NV50_SUBCH_3D && F.log[i].mthd == mthd) return i;
    return F.nlog;
}

/* a draw: the alpha test's enable and MULTISAMPLE_CTRL it ran with */
#define WANT(test, ctrl, ...) do { draw1(); CHECKF(M(NV50_3D_ALPHA_TEST_ENABLE) == (test) && \
    M(NV50_3D_MULTISAMPLE_CTRL) == (ctrl), __VA_ARGS__); } while (0)

static void forced(void)
{
    const char *what = "forced 4x";
    GLboolean b = GL_FALSE;
    GLint fn = 0;
    GLfloat ref = -1.0f;
    setup_fsaa = 4;
    CHECK(setup(37, 23, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    setup_fsaa = 0;
    CHECK(gl_drv_drawable_samples(D) == 4);
    G(Enable)(GL_ALPHA_TEST);
    G(AlphaFunc)(GL_GEQUAL, 0.5f);
    F.taa = 0;
    WANT(1, 0, "%s: the switch off: the alpha test, no alpha to coverage", what);
    F.taa = 1;
    WANT(0, 1, "%s: the switch on: alpha to coverage instead of the test", what);
    /* what GL reports stays the application's */
    G(GetBooleanv)(GL_ALPHA_TEST, &b);
    G(GetIntegerv)(GL_ALPHA_TEST_FUNC, &fn);
    G(GetFloatv)(GL_ALPHA_TEST_REF, &ref);
    CHECKF(G(IsEnabled)(GL_ALPHA_TEST) && b && fn == GL_GEQUAL && ref == 0.5f && G(GetError)() == GL_NO_ERROR,
           "%s: glIsEnabled and glGet answer the application's alpha test", what);
    G(AlphaFunc)(GL_GREATER, 0.25f);
    WANT(0, 1, "%s: GL_GREATER 0.25 (the band's end)", what);
    G(AlphaFunc)(GL_GREATER, 0.75f);
    WANT(0, 1, "%s: GL_GREATER 0.75 (the band's end)", what);
    G(AlphaFunc)(GL_GREATER, 0.2f);
    WANT(1, 0, "%s: GL_GREATER 0.2: outside the band", what);
    G(AlphaFunc)(GL_GREATER, 0.0f);
    WANT(1, 0, "%s: GL_GREATER 0: outside the band", what);
    G(AlphaFunc)(GL_LESS, 0.5f);
    WANT(1, 0, "%s: GL_LESS 0.5: not a cutout's function", what);
    G(AlphaFunc)(GL_GEQUAL, 0.5f);
    WANT(0, 1, "%s: GL_GEQUAL 0.5 again", what);
    /* blending */
    G(Enable)(GL_BLEND);
    G(BlendFunc)(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    WANT(1, 0, "%s: blending SRC_ALPHA: the test alone", what);
    G(BlendFunc)(GL_ONE, GL_ZERO);
    WANT(0, 1, "%s: blending ONE, ZERO: as without blending", what);
    G(BlendFunc)(GL_DST_COLOR, GL_ZERO);
    WANT(1, 0, "%s: blending DST_COLOR, ZERO: the test alone (variant 0)", what);
    gl_scr.os.taa_variant = NV50_TAA_VARIANT_BLEND;
    G(BlendFunc)(GL_ZERO, GL_SRC_COLOR);
    WANT(0, 1, "%s: variant +16: blending that reads no source alpha takes it", what);
    G(Disable)(GL_BLEND);
    G(BlendFunc)(GL_ONE, GL_ZERO);
    gl_scr.os.taa_variant = NV50_TAA_VARIANT_KEEP;
    G(AlphaFunc)(GL_GEQUAL, 0.5f);
    WANT(1, 1, "%s: variant 1: the test kept beside alpha to coverage", what);
    gl_scr.os.taa_variant = NV50_TAA_VARIANT_REPLACE;
    G(AlphaFunc)(GL_GEQUAL, 0.5f);
    WANT(0, 1, "%s: variant 2: the test replaced", what);
    gl_scr.os.taa_variant = 0;
    /* meta quads: the program's alpha test, never alpha to coverage */
    {
        static const GLubyte bits[8] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
        static GLubyte img[4 * 4 * 4];
        u32 at;
        memset(img, 0x80, sizeof img);
        G(RasterPos2f)(0.0f, 0.0f);
        fake_log_reset(&F);
        G(Bitmap)(8, 8, 0.0f, 0.0f, 0.0f, 0.0f, bits);
        G(Flush)();
        at = log_find(NV50_3D_VERTEX_BEGIN_GL, 0);
        CHECKF(at < F.nlog && log_last(NV50_3D_ALPHA_TEST_ENABLE, at, 0xdead) == 1 &&
               log_last(NV50_3D_MULTISAMPLE_CTRL, at, 0xdead) == 0, "%s: glBitmap's quad: test %x ctrl %x", what,
               log_last(NV50_3D_ALPHA_TEST_ENABLE, at, 0xdead), log_last(NV50_3D_MULTISAMPLE_CTRL, at, 0xdead));
        fake_log_reset(&F);
        G(DrawPixels)(4, 4, GL_RGBA, GL_UNSIGNED_BYTE, img);
        G(Flush)();
        at = log_find(NV50_3D_VERTEX_BEGIN_GL, 0);
        CHECKF(at < F.nlog && log_last(NV50_3D_ALPHA_TEST_ENABLE, at, 0xdead) == 1 &&
               log_last(NV50_3D_MULTISAMPLE_CTRL, at, 0xdead) == 0, "%s: glDrawPixels' quad: test %x ctrl %x", what,
               log_last(NV50_3D_ALPHA_TEST_ENABLE, at, 0xdead), log_last(NV50_3D_MULTISAMPLE_CTRL, at, 0xdead));
        G(Clear)(GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    }
    WANT(0, 1, "%s: the application's draw after the meta quads", what);
    /* a later draw without the test: no alpha to coverage left behind */
    G(Disable)(GL_ALPHA_TEST);
    WANT(0, 0, "%s: the test off: no alpha to coverage", what);
    G(Enable)(GL_ALPHA_TEST);
    WANT(0, 1, "%s: the test on again", what);
    /* the switch off between batches */
    F.taa = 0;
    WANT(1, 0, "%s: the switch off again: the test, no alpha to coverage", what);
    G(Disable)(GL_ALPHA_TEST);
    teardown();
}

static void one_sample(void)
{
    CHECK(setup(37, 23, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    CHECK(gl_drv_drawable_samples(D) == 1);
    F.taa = 1;
    G(Enable)(GL_ALPHA_TEST);
    G(AlphaFunc)(GL_GEQUAL, 0.5f);
    WANT(1, 0, "1x: the alpha test alone");
    teardown();
}

static void format_samples(void)
{
    const char *what = "a pixel format's 4x";
    setup_samples = 4;
    setup_opts = GL_OPT_EXT_TEST;
    CHECK(setup(37, 23, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    setup_samples = 0;
    setup_opts = 0;
    CHECK(gl_drv_drawable_samples(D) == 4 && gl_drv_drawable_app_ms(D));
    F.taa = 1;
    G(Enable)(GL_ALPHA_TEST);
    G(AlphaFunc)(GL_GEQUAL, 0.5f);
    WANT(0, 1, "%s, GL_MULTISAMPLE on: alpha to coverage", what);
    G(Disable)(GL_MULTISAMPLE);
    WANT(1, 0, "%s, GL_MULTISAMPLE off: the alpha test alone", what);
    G(Enable)(GL_MULTISAMPLE);
    G(Enable)(GL_SAMPLE_ALPHA_TO_COVERAGE);
    WANT(1, 1, "%s, the application's alpha to coverage: its own, beside its test", what);
    G(Disable)(GL_SAMPLE_ALPHA_TO_COVERAGE);
    G(Enable)(GL_SAMPLE_ALPHA_TO_ONE);
    WANT(1, 0x10, "%s, the application's alpha to one: its own, beside its test", what);
    G(Disable)(GL_SAMPLE_ALPHA_TO_ONE);
    WANT(0, 1, "%s: alpha to coverage again", what);
    teardown();
}

int main(void)
{
    forced();
    one_sample();
    format_samples();
    return done("test_gl_taa");
}
