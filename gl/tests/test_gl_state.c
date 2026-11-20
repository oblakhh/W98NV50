/* SPDX-License-Identifier: MIT */
/* test_gl_state.c - the state tracker: GL 1.1's initial values and errors
 * through glGet, and what the emitters send for each state (decoded from
 * the fake channel): the viewport transform with the y flip and GL's clip
 * z, the scissor rows, faces, depth, stencil, blending, masks, clears, and
 * a context switch re-sending everything. */
#include "gltest.h"
#include "ir/ir.h"

#define S3 NV50_SUBCH_3D
static u32 m3(u32 mthd) { return F.last[S3][mthd / 4]; }
static float f3(u32 mthd) { float f; u32 v = m3(mthd); memcpy(&f, &v, 4); return f; }

/* a point: everything a draw needs goes to the channel */
static void draw(void)
{
    G(Begin)(GL_POINTS);
    G(Vertex2f)(0.0f, 0.0f);
    G(End)();
    G(Flush)();
}

int main(void)
{
    GLint iv[16];
    GLfloat fv[16];
    GLboolean bv[4];
    int i;
    CHECK(setup(64, 48, GL_DRV_COLOR_BGRA8, 24, 8) == 0);

    /* initial values (GL 1.1 tables 6.x) */
    G(GetIntegerv)(GL_VIEWPORT, iv);
    CHECK(iv[0] == 0 && iv[1] == 0 && iv[2] == 64 && iv[3] == 48);
    G(GetIntegerv)(GL_SCISSOR_BOX, iv);
    CHECK(iv[0] == 0 && iv[1] == 0 && iv[2] == 64 && iv[3] == 48);
    G(GetIntegerv)(GL_DEPTH_FUNC, iv);
    CHECK(iv[0] == GL_LESS);
    G(GetIntegerv)(GL_BLEND_SRC, iv);
    G(GetIntegerv)(GL_BLEND_DST, iv + 1);
    CHECK(iv[0] == GL_ONE && iv[1] == GL_ZERO);
    CHECK(G(IsEnabled)(GL_DITHER) == GL_TRUE && G(IsEnabled)(GL_DEPTH_TEST) == GL_FALSE);
    CHECK(G(IsEnabled)(GL_BLEND) == GL_FALSE && G(IsEnabled)(GL_CULL_FACE) == GL_FALSE);
    G(GetIntegerv)(GL_CULL_FACE_MODE, iv);
    G(GetIntegerv)(GL_FRONT_FACE, iv + 1);
    G(GetIntegerv)(GL_SHADE_MODEL, iv + 2);
    CHECK(iv[0] == GL_BACK && iv[1] == GL_CCW && iv[2] == GL_SMOOTH);
    G(GetBooleanv)(GL_COLOR_WRITEMASK, bv);
    CHECK(bv[0] && bv[1] && bv[2] && bv[3]);
    G(GetFloatv)(GL_DEPTH_RANGE, fv);
    CHECK(fv[0] == 0.0f && fv[1] == 1.0f);
    G(GetFloatv)(GL_DEPTH_CLEAR_VALUE, fv);
    CHECK(fv[0] == 1.0f);
    G(GetIntegerv)(GL_PACK_ALIGNMENT, iv);
    G(GetIntegerv)(GL_UNPACK_ALIGNMENT, iv + 1);
    CHECK(iv[0] == 4 && iv[1] == 4);
    G(GetIntegerv)(GL_DRAW_BUFFER, iv);
    G(GetIntegerv)(GL_STENCIL_VALUE_MASK, iv + 1);
    CHECK(iv[0] == GL_BACK && (GLuint)iv[1] == ~0u);
    G(GetIntegerv)(GL_RED_BITS, iv);
    G(GetIntegerv)(GL_ALPHA_BITS, iv + 1);
    G(GetIntegerv)(GL_DEPTH_BITS, iv + 2);
    G(GetIntegerv)(GL_STENCIL_BITS, iv + 3);
    CHECK(iv[0] == 8 && iv[1] == 8 && iv[2] == 24 && iv[3] == 8);
    G(GetFloatv)(GL_MODELVIEW_MATRIX, fv);
    for (i = 0; i < 16; i++) CHECK(fv[i] == ((i % 5) == 0 ? 1.0f : 0.0f));
    G(GetIntegerv)(GL_MATRIX_MODE, iv);
    CHECK(iv[0] == GL_MODELVIEW);
    CHECK(G(GetError)() == GL_NO_ERROR);
    /* colours to integers: [0, 1] onto the whole range (6.1.2) */
    G(ClearColor)(1.0f, 0.5f, 0.0f, 2.0f);
    G(GetIntegerv)(GL_COLOR_CLEAR_VALUE, iv);
    CHECK(iv[0] == 2147483647 && iv[1] > 1073741000 && iv[1] < 1073742000 && iv[2] == 0 && iv[3] == 2147483647);
    G(GetFloatv)(GL_COLOR_CLEAR_VALUE, fv);
    CHECK(fv[3] == 1.0f);               /* clamped (4.2.3) */
    /* errors leave the state alone */
    G(DepthFunc)(0x1234);
    CHECK(G(GetError)() == GL_INVALID_ENUM);
    G(GetIntegerv)(GL_DEPTH_FUNC, iv);
    CHECK(iv[0] == GL_LESS);
    G(BlendFunc)(GL_SRC_COLOR, GL_ZERO);   /* not a source factor in GL 1.1 */
    CHECK(G(GetError)() == GL_INVALID_ENUM);
    G(BlendFunc)(GL_ONE, GL_DST_COLOR);    /* not a destination factor */
    CHECK(G(GetError)() == GL_INVALID_ENUM);
    G(StencilOp)(GL_KEEP, 0x8507, GL_KEEP); /* INCR_WRAP is not GL 1.1 */
    CHECK(G(GetError)() == GL_INVALID_ENUM);
    G(LineWidth)(0.0f);
    CHECK(G(GetError)() == GL_INVALID_VALUE);
    G(PixelStorei)(GL_PACK_ALIGNMENT, 3);
    CHECK(G(GetError)() == GL_INVALID_VALUE);
    G(Scissor)(0, 0, -1, 1);
    CHECK(G(GetError)() == GL_INVALID_VALUE);
    G(Hint)(GL_FOG_HINT, GL_ZERO);
    CHECK(G(GetError)() == GL_INVALID_ENUM);
    G(Hint)(0x8192, GL_NICEST);         /* GL_GENERATE_MIPMAP_HINT_SGIS: no GL 1.1 target */
    CHECK(G(GetError)() == GL_INVALID_ENUM);
    /* every GL 1.1 target is kept; a mode gl/ does not follow is logged
     * once a target (GL_NICEST is what it does for perspective and fog) */
    {
        static const GLenum t[5] = { GL_PERSPECTIVE_CORRECTION_HINT, GL_POINT_SMOOTH_HINT, GL_LINE_SMOOTH_HINT,
                                     GL_POLYGON_SMOOTH_HINT, GL_FOG_HINT };
        u32 k, lines;
        for (k = 0; k < 5; k++) {
            lines = F.lines;
            G(Hint)(t[k], GL_NICEST);
            G(GetIntegerv)(t[k], iv);
            CHECK(iv[0] == GL_NICEST && G(GetError)() == GL_NO_ERROR);
            CHECK(F.lines == lines + (k == 0 || k == 4 ? 0u : 1u));
            lines = F.lines;
            G(Hint)(t[k], GL_FASTEST);
            G(GetIntegerv)(t[k], iv);
            CHECK(iv[0] == GL_FASTEST && G(GetError)() == GL_NO_ERROR);
            CHECK(F.lines == lines + (k == 0 || k == 4 ? 1u : 0u) && strstr(F.last_line, "not followed"));
            lines = F.lines;
            G(Hint)(t[k], GL_FASTEST);
            G(Hint)(t[k], GL_DONT_CARE);
            CHECK(F.lines == lines && G(GetError)() == GL_NO_ERROR);
        }
        G(Begin)(GL_POINTS);
        G(Hint)(GL_FOG_HINT, GL_NICEST);
        G(End)();
        CHECK(G(GetError)() == GL_INVALID_OPERATION);
        G(GetIntegerv)(GL_FOG_HINT, iv);
        CHECK(iv[0] == GL_DONT_CARE);
    }
    G(DrawBuffer)(GL_AUX0);
    CHECK(G(GetError)() == GL_INVALID_OPERATION);
    G(GetIntegerv)(0x1234, iv);
    CHECK(G(GetError)() == GL_INVALID_ENUM);
    G(Begin)(GL_POINTS);
    G(Enable)(GL_BLEND);
    CHECK(G(GetError)() == GL_INVALID_OPERATION);   /* GetError inside glBegin is an error itself */
    G(End)();
    CHECK(G(GetError)() == GL_INVALID_OPERATION && G(IsEnabled)(GL_BLEND) == GL_FALSE);
    CHECK(G(GetError)() == GL_NO_ERROR);
    /* a cap that is not drawn yet: accepted, logged once; lighting is drawn (G21): no line */
    {
        u32 lines = F.lines;
        G(Enable)(GL_LINE_STIPPLE);
        CHECK(G(GetError)() == GL_NO_ERROR && G(IsEnabled)(GL_LINE_STIPPLE) == GL_TRUE);
        CHECK(F.lines == lines + 1 && strstr(F.last_line, "not implemented"));
        G(Enable)(GL_LINE_STIPPLE);
        CHECK(F.lines == lines + 1);
        G(Disable)(GL_LINE_STIPPLE);
        G(Enable)(GL_LIGHTING);
        CHECK(G(GetError)() == GL_NO_ERROR && G(IsEnabled)(GL_LIGHTING) == GL_TRUE && F.lines == lines + 1);
        G(Disable)(GL_LIGHTING);
    }

    /* GL's conventions over g3d_init's (hwstate.c init) */
    draw();
    CHECK(m3(NV50_3D_VIEWPORT_TRANSFORM_EN) == 1);
    CHECK(m3(NV50_3D_DEPTH_CLIP_NEGATIVE_Z) == 0);
    CHECK(m3(NV50_3D_PROVOKING_VERTEX_LAST) == 1);
    CHECK(m3(NV50_3D_PIXEL_CENTER_INTEGER) == 0);
    CHECK(m3(NV50_3D_SCREEN_Y_CONTROL) == 0);
    /* the viewport: y flipped onto rows from the top, z (f - n)/2 z + (n + f)/2 */
    G(Viewport)(10, 20, 30, 40);
    draw();
    CHECK(f3(NV50_3D_VIEWPORT_SCALE_X(0)) == 15.0f && f3(NV50_3D_VIEWPORT_SCALE_Y(0)) == -20.0f);
    CHECK(f3(NV50_3D_VIEWPORT_TRANSLATE_X(0)) == 25.0f && f3(NV50_3D_VIEWPORT_TRANSLATE_Y(0)) == 8.0f);
    CHECK(f3(NV50_3D_VIEWPORT_SCALE_Z(0)) == 0.5f && f3(NV50_3D_VIEWPORT_TRANSLATE_Z(0)) == 0.5f);
    CHECK(f3(NV50_3D_DEPTH_RANGE_NEAR(0)) == 0.0f && f3(NV50_3D_DEPTH_RANGE_FAR(0)) == 1.0f);
    G(DepthRange)(0.9, 0.1);
    draw();
    CHECK(f3(NV50_3D_VIEWPORT_SCALE_Z(0)) < -0.399f && f3(NV50_3D_VIEWPORT_SCALE_Z(0)) > -0.401f);
    CHECK(f3(NV50_3D_VIEWPORT_TRANSLATE_Z(0)) > 0.499f && f3(NV50_3D_VIEWPORT_TRANSLATE_Z(0)) < 0.501f);
    CHECK(f3(NV50_3D_DEPTH_RANGE_NEAR(0)) < 0.1001f && f3(NV50_3D_DEPTH_RANGE_FAR(0)) > 0.8999f);
    G(DepthRange)(0.0, 1.0);
    /* a viewport beyond the limit: clamped (2.10.1) */
    G(Viewport)(0, 0, 9000, 100);
    G(GetIntegerv)(GL_VIEWPORT, iv);
    CHECK(iv[2] == 8192 && iv[3] == 100);
    G(Viewport)(0, 0, 64, 48);
    /* the scissor box in rows from the top */
    G(Enable)(GL_SCISSOR_TEST);
    G(Scissor)(5, 6, 10, 12);
    draw();
    CHECK(m3(NV50_3D_SCISSOR_HORIZ(0)) == (15u << 16 | 5u) && m3(NV50_3D_SCISSOR_VERT(0)) == (42u << 16 | 30u));
    G(Scissor)(-5, 40, 100, 100);       /* clipped to the drawable */
    draw();
    CHECK(m3(NV50_3D_SCISSOR_HORIZ(0)) == (64u << 16 | 0u) && m3(NV50_3D_SCISSOR_VERT(0)) == (8u << 16 | 0u));
    G(Disable)(GL_SCISSOR_TEST);
    draw();
    CHECK(m3(NV50_3D_SCISSOR_HORIZ(0)) == (64u << 16) && m3(NV50_3D_SCISSOR_VERT(0)) == (48u << 16));
    /* faces: GL's sense on the stored picture (hwstate.c) */
    G(Enable)(GL_CULL_FACE);
    draw();
    CHECK(m3(NV50_3D_CULL_FACE_ENABLE) == 1 && m3(NV50_3D_FRONT_FACE) == NV50_3D_FRONT_FACE_CCW &&
          m3(NV50_3D_CULL_FACE) == NV50_3D_CULL_FACE_BACK);
    G(FrontFace)(GL_CW);
    G(CullFace)(GL_FRONT_AND_BACK);
    draw();
    CHECK(m3(NV50_3D_FRONT_FACE) == NV50_3D_FRONT_FACE_CW && m3(NV50_3D_CULL_FACE) == NV50_3D_CULL_FACE_FRONT_AND_BACK);
    G(Disable)(GL_CULL_FACE);
    G(FrontFace)(GL_CCW);
    G(ShadeModel)(GL_FLAT);
    G(PolygonMode)(GL_BACK, GL_LINE);
    draw();
    CHECK(m3(NV50_3D_SHADE_MODEL) == NV50_3D_SHADE_MODEL_FLAT && m3(NV50_3D_CULL_FACE_ENABLE) == 0);
    CHECK(m3(NV50_3D_POLYGON_MODE_FRONT) == GL_FILL && m3(NV50_3D_POLYGON_MODE_BACK) == GL_LINE);
    /* GL_FLAT is the pixel program's: its key has `flat`, its colour inputs are flat inputs
     * (keys.h ffps_key.flat: SHADE_MODEL FLAT alone gives c w_pixel / w_vertex) */
    {
        const struct gl_prog *fp = gl_scr.fp;
        u32 k;
        CHECK(fp && ((const struct ffps_key *)fp->key)->flat == 1);
        for (k = 0; fp && k < fp->info.ninput; k++)
            if (fp->info.in[k].sem == IR_SEM_COLOR) CHECK(fp->info.in[k].flat == 1);
        G(ShadeModel)(GL_SMOOTH);
        draw();
        fp = gl_scr.fp;
        CHECK(fp && ((const struct ffps_key *)fp->key)->flat == 0);
        for (k = 0; fp && k < fp->info.ninput; k++)
            if (fp->info.in[k].sem == IR_SEM_COLOR) CHECK(fp->info.in[k].flat == 0);
    }
    G(ShadeModel)(GL_SMOOTH);
    G(PolygonMode)(GL_FRONT_AND_BACK, GL_FILL);
    /* depth: the mask, the function; no depth buffer, no test */
    G(Enable)(GL_DEPTH_TEST);
    G(DepthFunc)(GL_GREATER);
    G(DepthMask)(GL_FALSE);
    draw();
    CHECK(m3(NV50_3D_DEPTH_TEST_ENABLE) == 1 && m3(NV50_3D_DEPTH_WRITE_ENABLE) == 0 && m3(NV50_3D_DEPTH_TEST_FUNC) == 0x204);
    G(DepthMask)(GL_TRUE);
    draw();
    CHECK(m3(NV50_3D_DEPTH_WRITE_ENABLE) == 1);
    G(Disable)(GL_DEPTH_TEST);
    draw();
    CHECK(m3(NV50_3D_DEPTH_TEST_ENABLE) == 0 && m3(NV50_3D_DEPTH_WRITE_ENABLE) == 0);   /* 4.1.6: no test, no write */
    /* stencil: GL's numbers through, the reference clamped to 8 bits */
    G(Enable)(GL_STENCIL_TEST);
    G(StencilFunc)(GL_EQUAL, 300, 0x1ff);
    G(StencilOp)(GL_KEEP, GL_INCR, GL_INVERT);
    G(StencilMask)(0xf0f);
    draw();
    CHECK(m3(NV50_3D_STENCIL_ENABLE) == 1 && m3(NV50_3D_STENCIL_FRONT_OP_FAIL) == 0x1e00 &&
          m3(NV50_3D_STENCIL_FRONT_OP_ZFAIL) == 0x1e02 && m3(NV50_3D_STENCIL_FRONT_OP_ZPASS) == 0x150a);
    CHECK(m3(NV50_3D_STENCIL_FRONT_FUNC_FUNC) == 0x202 && m3(NV50_3D_STENCIL_FRONT_FUNC_REF) == 255 &&
          m3(NV50_3D_STENCIL_FRONT_MASK) == 0x0f && m3(NV50_3D_STENCIL_FRONT_FUNC_MASK) == 0xff);
    G(Disable)(GL_STENCIL_TEST);
    G(StencilMask)(~0u);
    draw();
    CHECK(m3(NV50_3D_STENCIL_ENABLE) == 0);
    /* blending: G80_BLEND_FACTOR = 0x4000 | GL's factor; the colour mask */
    G(Enable)(GL_BLEND);
    G(BlendFunc)(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    G(ColorMask)(GL_TRUE, GL_FALSE, GL_TRUE, GL_FALSE);
    draw();
    CHECK(m3(NV50_3D_BLEND_ENABLE(0)) == 1 && m3(NV50_3D_BLEND_EQUATION_RGB) == 0x8006);
    CHECK(m3(NV50_3D_BLEND_FUNC_SRC_RGB) == 0x4302 && m3(NV50_3D_BLEND_FUNC_DST_RGB) == 0x4303);
    CHECK(m3(NV50_3D_BLEND_FUNC_SRC_ALPHA) == 0x4302 && m3(NV50_3D_BLEND_FUNC_DST_ALPHA) == 0x4303);
    CHECK(m3(NV50_3D_COLOR_MASK(0)) == 0x0101);
    G(DrawBuffer)(GL_NONE);
    draw();
    CHECK(m3(NV50_3D_COLOR_MASK(0)) == 0);
    G(DrawBuffer)(GL_BACK);
    G(ColorMask)(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    G(Disable)(GL_BLEND);
    /* alpha test: the reference clamped */
    G(Enable)(GL_ALPHA_TEST);
    G(AlphaFunc)(GL_GEQUAL, 2.0f);
    draw();
    CHECK(m3(NV50_3D_ALPHA_TEST_ENABLE) == 1 && f3(NV50_3D_ALPHA_TEST_REF) == 1.0f && m3(NV50_3D_ALPHA_TEST_FUNC) == 0x206);
    G(Disable)(GL_ALPHA_TEST);
    /* polygon offset in GL's units; sizes clamped to what caps.c reports */
    G(Enable)(GL_POLYGON_OFFSET_FILL);
    G(PolygonOffset)(-1.0f, -2.0f);
    G(PointSize)(5.0f);
    G(LineWidth)(7.0f);
    draw();
    CHECK(m3(NV50_3D_POLYGON_OFFSET_FILL_ENABLE) == 1 && m3(NV50_3D_POLYGON_OFFSET_LINE_ENABLE) == 0);
    CHECK(f3(NV50_3D_POLYGON_OFFSET_FACTOR) == -1.0f && f3(NV50_3D_POLYGON_OFFSET_UNITS) == -2.0f);
    CHECK(f3(NV50_3D_POINT_SIZE) == 1.0f && f3(NV50_3D_LINE_WIDTH) == 1.0f);
    G(Disable)(GL_POLYGON_OFFSET_FILL);
    G(PointSize)(1.0f);
    G(LineWidth)(1.0f);
    /* clears: the channels of the mask, depth with the depth mask, stencil
     * with a stencil mask; the scissor box in rows, then the whole target */
    fake_log_reset(&F);
    G(ColorMask)(GL_TRUE, GL_FALSE, GL_TRUE, GL_TRUE);
    G(Clear)(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    G(Flush)();
    CHECK(fake_nth(&F, S3, NV50_3D_CLEAR_BUFFERS, 0) == (NV50_3D_CLEAR_BUFFERS_R | NV50_3D_CLEAR_BUFFERS_B |
                                                        NV50_3D_CLEAR_BUFFERS_A | NV50_3D_CLEAR_BUFFERS_Z |
                                                        NV50_3D_CLEAR_BUFFERS_S));
    G(ColorMask)(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    G(DepthMask)(GL_FALSE);
    G(StencilMask)(0);
    G(Clear)(GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    G(Flush)();
    CHECK(fake_count(&F, S3, NV50_3D_CLEAR_BUFFERS) == 1);   /* nothing to clear: nothing sent */
    G(DepthMask)(GL_TRUE);
    G(StencilMask)(~0u);
    G(Enable)(GL_SCISSOR_TEST);
    G(Scissor)(5, 6, 10, 12);
    fake_log_reset(&F);
    G(Clear)(GL_COLOR_BUFFER_BIT);
    G(Flush)();
    CHECK(fake_nth(&F, S3, NV50_3D_SCREEN_SCISSOR_HORIZ, 0) == (5u | 10u << 16) &&
          fake_nth(&F, S3, NV50_3D_SCREEN_SCISSOR_VERT, 0) == (30u | 12u << 16));
    CHECK(fake_nth(&F, S3, NV50_3D_SCREEN_SCISSOR_HORIZ, 1) == 64u << 16 &&
          fake_nth(&F, S3, NV50_3D_SCREEN_SCISSOR_VERT, 1) == 48u << 16);
    G(Disable)(GL_SCISSOR_TEST);
    G(Clear)(0x10000);
    CHECK(G(GetError)() == GL_INVALID_VALUE);

    /* a second context: its own state goes out when it draws, and the
     * first one's again when it is current once more */
    {
        struct gl_context *c2 = gl_drv_context_create();
        CHECK(c2 != NULL);
        G(Enable)(GL_DEPTH_TEST);
        G(DepthFunc)(GL_GEQUAL);
        draw();
        CHECK(m3(NV50_3D_DEPTH_TEST_FUNC) == 0x206);
        gl_drv_make_current(c2, D);
        G(GetIntegerv)(GL_VIEWPORT, iv);  /* its first make-current: the drawable's size */
        CHECK(iv[2] == 64 && iv[3] == 48);
        draw();
        CHECK(m3(NV50_3D_DEPTH_TEST_ENABLE) == 0 && m3(NV50_3D_DEPTH_TEST_FUNC) == GL_LESS);
        gl_drv_make_current(C, D);
        draw();
        CHECK(m3(NV50_3D_DEPTH_TEST_ENABLE) == 1 && m3(NV50_3D_DEPTH_TEST_FUNC) == 0x206);
        gl_drv_context_destroy(c2);
        G(Disable)(GL_DEPTH_TEST);
    }
    /* a second drawable: switching to it kicks what was drawn into the
     * first (its last_seq covers it), destroying a bound one kicks too */
    {
        struct gl_drawable_desc dd;
        struct gl_drawable *d2;
        u32 k0, seq0 = D->last_seq;
        dd.width = 20; dd.height = 10; dd.color = GL_DRV_COLOR_BGRA8; dd.depth_bits = 24; dd.stencil_bits = 8;
        CHECK((d2 = gl_drv_drawable_create(&dd)) != NULL);
        G(Begin)(GL_POINTS); G(Vertex2f)(0.0f, 0.0f); G(End)();     /* into D, not kicked */
        gl_drv_make_current(C, d2);
        k0 = F.kicks;
        G(Begin)(GL_POINTS); G(Vertex2f)(0.0f, 0.0f); G(End)();     /* binds d2 */
        CHECK(F.kicks == k0 + 1 && D->last_seq != seq0 && D->last_seq == F.seq);
        G(GetIntegerv)(GL_VIEWPORT, iv);      /* the context's viewport stays (2.10.1) */
        CHECK(iv[2] == 64 && iv[3] == 48);
        k0 = F.kicks;
        gl_drv_make_current(C, D);
        gl_drv_drawable_destroy(d2);
        CHECK(F.kicks == k0 + 1 && gl_scr.fb == NULL);
        draw();
        CHECK(gl_scr.fb == D);
        G(Viewport)(0, 0, 64, 48);
    }
    CHECK(G(GetError)() == GL_NO_ERROR);
    CHECK(F.bad_headers == 0);
    teardown();

    /* a pixel format without depth and stencil (4.1.5, 4.1.6) */
    CHECK(setup(32, 32, GL_DRV_COLOR_B5G6R5, 0, 0) == 0);
    G(Enable)(GL_DEPTH_TEST);
    G(Enable)(GL_STENCIL_TEST);
    draw();
    CHECK(m3(NV50_3D_DEPTH_TEST_ENABLE) == 0 && m3(NV50_3D_STENCIL_ENABLE) == 0);
    G(GetIntegerv)(GL_GREEN_BITS, iv);
    G(GetIntegerv)(GL_ALPHA_BITS, iv + 1);
    G(GetIntegerv)(GL_DEPTH_BITS, iv + 2);
    CHECK(iv[0] == 6 && iv[1] == 0 && iv[2] == 0);
    teardown();

    /* display lists (G9): calling one that is not defined does nothing and
     * is no error (5.4), inside glBegin/glEnd too (the lists themselves:
     * test_gl_list) */
    CHECK(setup(16, 16, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    {
        static const GLenum types[10] = { GL_BYTE, GL_UNSIGNED_BYTE, GL_SHORT, GL_UNSIGNED_SHORT, GL_INT, GL_UNSIGNED_INT,
                                          GL_FLOAT, GL_2_BYTES, GL_3_BYTES, GL_4_BYTES };
        u32 words, lines;
        draw();
        F.lines = 0;
        words = F.nlog;
        G(CallList)(1);
        CHECK(G(GetError)() == GL_NO_ERROR && F.lines == 0);
        G(CallList)(0);
        for (i = 0; i < 10; i++) G(CallLists)(3, types[i], "\1\2\3\4\5\6\7\10\11\12\13\14");
        CHECK(G(GetError)() == GL_NO_ERROR && F.lines == 0 && F.nlog == words);
        G(Begin)(GL_TRIANGLES);
        G(Vertex2f)(0.0f, 0.0f);
        G(CallList)(7);
        G(CallLists)(2, GL_UNSIGNED_BYTE, "\1\2");
        G(Vertex2f)(1.0f, 0.0f);
        G(Vertex2f)(0.0f, 1.0f);
        G(End)();
        G(Flush)();
        CHECK(G(GetError)() == GL_NO_ERROR && C->in_begin == 0 && F.draw.n == 3);
        G(CallLists)(-1, GL_UNSIGNED_BYTE, NULL);
        CHECK(G(GetError)() == GL_INVALID_VALUE);
        G(CallLists)(1, GL_DOUBLE, NULL);
        CHECK(G(GetError)() == GL_INVALID_ENUM);
        G(CallLists)(0, GL_UNSIGNED_BYTE, NULL);
        CHECK(G(GetError)() == GL_NO_ERROR);
        CHECK(G(IsList)(1) == GL_FALSE && G(IsList)(0) == GL_FALSE && G(GetError)() == GL_NO_ERROR);
        G(DeleteLists)(1, 10);
        CHECK(G(GetError)() == GL_NO_ERROR);
        G(DeleteLists)(1, -1);
        CHECK(G(GetError)() == GL_INVALID_VALUE);
        G(Begin)(GL_POINTS);
        CHECK(G(IsList)(1) == GL_FALSE);
        G(DeleteLists)(1, 1);
        G(End)();
        CHECK(G(GetError)() == GL_INVALID_OPERATION);
        lines = F.lines;
        G(NewList)(1, GL_COMPILE);          /* an empty list is one */
        G(EndList)();
        CHECK(G(GetError)() == GL_NO_ERROR && F.lines == lines && G(IsList)(1) == GL_TRUE);
        G(DeleteLists)(1, 1);
        CHECK(G(IsList)(1) == GL_FALSE);
    }
    /* docs/plans/gl11-plan.md WP0: the evaluator map enables (their own
     * word, gl_state.eval_en) and GL_INDEX_LOGIC_OP are recorded and
     * answered like the other enables not drawn yet */
    {
        GLint v = -1;
        CHECK(G(IsEnabled)(GL_MAP1_COLOR_4) == GL_FALSE && G(IsEnabled)(GL_MAP2_VERTEX_4) == GL_FALSE);
        G(Enable)(GL_MAP2_VERTEX_4);
        G(Enable)(GL_MAP1_COLOR_4);
        G(Enable)(GL_INDEX_LOGIC_OP);
        CHECK(G(GetError)() == GL_NO_ERROR);
        CHECK(G(IsEnabled)(GL_MAP2_VERTEX_4) == GL_TRUE && G(IsEnabled)(GL_MAP1_COLOR_4) == GL_TRUE);
        CHECK(G(IsEnabled)(GL_MAP1_VERTEX_4) == GL_FALSE && G(IsEnabled)(GL_MAP2_COLOR_4) == GL_FALSE);
        CHECK(C->st.eval_en == (GLC_EVAL_BIT(GLC_MAP1_COLOR_4) | GLC_EVAL_BIT(GLC_MAP2_VERTEX_4)));
        CHECK(G(IsEnabled)(GL_INDEX_LOGIC_OP) == GL_TRUE);
        G(GetIntegerv)(GL_MAP2_VERTEX_4, &v);
        CHECK(v == 1 && G(GetError)() == GL_NO_ERROR);
        G(Disable)(GL_MAP2_VERTEX_4);
        G(Disable)(GL_MAP1_COLOR_4);
        G(Disable)(GL_INDEX_LOGIC_OP);
        CHECK(C->st.eval_en == 0 && G(IsEnabled)(GL_INDEX_LOGIC_OP) == GL_FALSE && G(GetError)() == GL_NO_ERROR);
        G(Enable)(GL_MAP1_COLOR_4 + 9);     /* between the two sets: no map */
        CHECK(G(GetError)() == GL_INVALID_ENUM);
        /* the pixel store's state, answered from c->pack, c->unpack */
        G(PixelStorei)(GL_UNPACK_ALIGNMENT, 2);
        G(GetIntegerv)(GL_UNPACK_ALIGNMENT, &v);
        CHECK(v == 2 && C->unpack.alignment == 2 && C->pack.alignment == 4);
        G(GetIntegerv)(GL_PACK_ROW_LENGTH, &v);
        CHECK(v == 0 && G(GetError)() == GL_NO_ERROR);
        G(PixelStorei)(GL_UNPACK_ALIGNMENT, 4);
    }
    teardown();
    return done("test_gl_state");
}
