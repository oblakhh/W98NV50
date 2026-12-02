/* SPDX-License-Identifier: MIT */
/* test_gl_taa.c - transparency antialiasing in gl/ (docs/history/plans/transparency-aa-plan.md
 * TA3, hwstate.c gl_hw_taa) over the fake channel: the methods each state
 * sends, ALPHA_TEST_ENABLE and MULTISAMPLE_CTRL written from one decision:
 * the switch off (gl_os.taa answering 0), forced 4x with GL_GEQUAL 0.5 and
 * blending off (alpha to coverage instead of the test), the reference
 * band's ends, blending on, GL_LESS, reference 0,
 * at 1x, a pixel format's samples with GL_MULTISAMPLE off and on, the
 * application's own alpha to coverage, glBitmap and glDrawPixels (meta
 * quads: the test as set, no alpha to coverage), a later draw without the
 * test (MULTISAMPLE_CTRL 0), gl_os.taa changing between batches, what
 * glIsEnabled and glGet answer (the application's state), the sharpened
 * alpha in the pixel key (the default and TaaVariant 3's widths; plain
 * with TaaVariant 2), and forced 2x (not taken). */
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
    WANT(1, 0, "%s: blending DST_COLOR, ZERO: the test alone", what);
    G(BlendFunc)(GL_ZERO, GL_SRC_COLOR);
    WANT(1, 0, "%s: blending ZERO, SRC_COLOR: the test alone", what);
    G(Disable)(GL_BLEND);
    G(BlendFunc)(GL_ONE, GL_ZERO);
    gl_scr.os.taa_variant = NV50_TAA_VARIANT_REPLACE;
    G(AlphaFunc)(GL_GEQUAL, 0.5f);
    WANT(0, 1, "%s: variant 2: the test replaced", what);
    gl_scr.os.taa_variant = 1;          /* the old "keep": the default now */
    G(AlphaFunc)(GL_GEQUAL, 0.5f);
    WANT(0, 1, "%s: variant 1: the default's, the test replaced", what);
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

/* The sharpened alpha (gl_hw_taa_sharp into the key's a2c fields): the
 * default's width from the derivatives, TaaVariant 3's constant width,
 * TaaVariant 2's plain alpha; and 2x not taken */
static void sharpened(void)
{
    const char *what = "forced 4x, TaaVariant 3";
    struct ffvs_key vk;
    struct ffps_key pk;
    setup_fsaa = 4;
    CHECK(setup(37, 23, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    setup_fsaa = 0;
    F.taa = 1;
    G(Enable)(GL_ALPHA_TEST);
    G(AlphaFunc)(GL_GEQUAL, 0.5f);
    WANT(0, 1, "forced 4x, the default: alpha to coverage instead of the test");
    gl_ffmap_keys(C, &vk, &pk);
    CHECKF(C->taa_sharp == (NV50_TAA_SHARP_DERIV | 128u << 8) && pk.a2c == NV50_TAA_SHARP_DERIV && pk.a2c_ref == 128,
           "forced 4x, the default: sharpened by the derivatives (%x, key %u %u)", C->taa_sharp, pk.a2c, pk.a2c_ref);
    gl_scr.os.taa_variant = NV50_TAA_VARIANT_REPLACE;
    WANT(0, 1, "forced 4x, TaaVariant 2: alpha to coverage instead of the test");
    gl_ffmap_keys(C, &vk, &pk);
    CHECKF(C->taa_sharp == 0 && pk.a2c == 0 && pk.a2c_ref == 0, "forced 4x, TaaVariant 2: the plain alpha (%x, key %u "
           "%u)", C->taa_sharp, pk.a2c, pk.a2c_ref);
    gl_scr.os.taa_variant = NV50_TAA_VARIANT_SHARPEN | 4u << 8;
    G(Enable)(GL_ALPHA_TEST);
    G(AlphaFunc)(GL_GEQUAL, 0.5f);
    WANT(0, 1, "%s, width 4: alpha to coverage instead of the test", what);
    gl_ffmap_keys(C, &vk, &pk);
    CHECKF(C->taa_sharp == (4u | 128u << 8) && pk.a2c == 4 && pk.a2c_ref == 128, "%s, width 4, GL_GEQUAL 0.5: "
           "sharpened %x, key %u %u", what, C->taa_sharp, pk.a2c, pk.a2c_ref);
    G(AlphaFunc)(GL_GREATER, 0.6f);
    WANT(0, 1, "%s, GL_GREATER 0.6", what);
    gl_ffmap_keys(C, &vk, &pk);
    CHECKF(pk.a2c == 4 && pk.a2c_ref == 154, "%s, GL_GREATER 0.6: passing from 154 (key %u %u)", what, pk.a2c,
           pk.a2c_ref);
    gl_scr.os.taa_variant = NV50_TAA_VARIANT_SHARPEN;
    G(AlphaFunc)(GL_GEQUAL, 0.5f);
    WANT(0, 1, "%s, no width: alpha to coverage", what);
    gl_ffmap_keys(C, &vk, &pk);
    CHECKF(pk.a2c == NV50_TAA_SHARP_DERIV && pk.a2c_ref == 128, "%s, no width: the derivatives' (key %u %u)", what, pk.a2c,
           pk.a2c_ref);
    G(Disable)(GL_ALPHA_TEST);
    WANT(0, 0, "%s: the test off", what);
    gl_ffmap_keys(C, &vk, &pk);
    CHECKF(C->taa_sharp == 0 && pk.a2c == 0 && pk.a2c_ref == 0, "%s, the test off: no sharpening (key %u %u)", what,
           pk.a2c, pk.a2c_ref);
    G(Enable)(GL_ALPHA_TEST);
    G(Enable)(GL_BLEND);
    G(BlendFunc)(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    WANT(1, 0, "%s, blending SRC_ALPHA: the test alone", what);
    CHECKF(C->taa_sharp == 0, "%s, blending SRC_ALPHA: no sharpening (%x)", what, C->taa_sharp);
    G(Disable)(GL_BLEND);
    G(BlendFunc)(GL_ONE, GL_ZERO);
    {
        static const GLubyte bits[8] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
        G(RasterPos2f)(0.0f, 0.0f);
        G(Bitmap)(8, 8, 0.0f, 0.0f, 0.0f, 0.0f, bits);
        G(Flush)();
        CHECKF(C->taa_sharp == 0, "%s: glBitmap's meta quad: no sharpening (%x)", what, C->taa_sharp);
    }
    WANT(0, 1, "%s: the application's draw after the meta quad", what);
    CHECKF(C->taa_sharp != 0, "%s: sharpened again after the meta quad", what);
    F.taa = 0;
    WANT(1, 0, "%s: the switch off", what);
    CHECKF(C->taa_sharp == 0, "%s, the switch off: no sharpening (%x)", what, C->taa_sharp);
    G(Disable)(GL_ALPHA_TEST);
    gl_scr.os.taa_variant = 0;
    teardown();
    /* 2x: never (the owner, 2026-12-02) */
    setup_fsaa = 2;
    CHECK(setup(37, 23, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    setup_fsaa = 0;
    CHECK(gl_drv_drawable_samples(D) == 2);
    F.taa = 1;
    G(Enable)(GL_ALPHA_TEST);
    G(AlphaFunc)(GL_GEQUAL, 0.5f);
    WANT(1, 0, "forced 2x: the alpha test alone");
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
    sharpened();
    one_sample();
    format_samples();
    return done("test_gl_taa");
}
