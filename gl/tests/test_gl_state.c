/* SPDX-License-Identifier: MIT */
/* test_gl_state.c - the state tracker: GL 1.1's initial values and errors
 * through glGet, and what the emitters send for each state (decoded from
 * the fake channel): the viewport transform with the y flip and GL's clip
 * z, the scissor rows, faces, depth, stencil, blending, masks, clears, and
 * a context switch re-sending everything; GL 1.4's blending and stencil
 * wrap (wp1), its point parameters (wp4). */
#include "gltest.h"
#include "ir/ir.h"
#include "frontend/ffconst.h"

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

/* the n-th value written to method m since the last log reset, ~0u if none */
static u32 nth(u32 mthd, u32 n) { return fake_nth(&F, S3, mthd, n); }

/* the methods written between VERTEX_BEGIN_GL and VERTEX_END_GL of the
 * last draw: EDGEFLAG's values in order (up to 8), and the count of inline
 * indices (VB_ELEMENT_U32's data words) */
static u32 edge_writes(u32 *vals, u32 *nidx)
{
    u32 i, begin = ~0u, n = 0;
    G(Flush)();                         /* the fake decodes what is kicked */
    for (i = 0; i < F.nlog; i++)
        if (F.log[i].subc == S3 && F.log[i].mthd == NV50_3D_VERTEX_BEGIN_GL) begin = i;
    *nidx = 0;
    if (begin == ~0u) return 0;
    for (i = begin + 1; i < F.nlog && !(F.log[i].subc == S3 && F.log[i].mthd == NV50_3D_VERTEX_END_GL); i++) {
        if (F.log[i].subc != S3) continue;
        if (F.log[i].mthd == NV50_3D_EDGEFLAG && n < 8) vals[n++] = F.log[i].val;
        if (F.log[i].mthd == NV50_3D_VB_ELEMENT_U32) (*nidx)++;
    }
    return n;
}

/* docs/history/plans/gl11-plan.md WP5: the rasterisation state and what goes to
 * the channel for it (nv50_state.c's sequences, hwstate.c) */
static void wp5(void)
{
    static const GLboolean yes = GL_TRUE;
    GLint iv[4];
    GLfloat fv[2];
    GLubyte pat[34 * 8], back[34 * 8];
    u32 ev[8], nidx, n, i, j;
    setup_opts = GL_OPT_EXT_TEST;       /* as gl-gpu runs it */
    CHECK(setup(64, 48, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    /* table 6.12, 6.15, 6.5's initial values */
    G(GetIntegerv)(GL_LINE_STIPPLE_PATTERN, iv);
    G(GetIntegerv)(GL_LINE_STIPPLE_REPEAT, iv + 1);
    G(GetIntegerv)(GL_LOGIC_OP_MODE, iv + 2);
    G(GetIntegerv)(GL_EDGE_FLAG, iv + 3);
    CHECK(iv[0] == 0xffff && iv[1] == 1 && iv[2] == GL_COPY && iv[3] == GL_TRUE);
    memset(back, 0, sizeof back);
    G(GetPolygonStipple)(back);
    for (i = 0; i < 128; i++) CHECK(back[i] == 0xff);
    CHECK(G(IsEnabled)(GL_LINE_STIPPLE) == GL_FALSE && G(IsEnabled)(GL_POLYGON_STIPPLE) == GL_FALSE &&
          G(IsEnabled)(GL_COLOR_LOGIC_OP) == GL_FALSE);
    G(GetFloatv)(GL_LINE_WIDTH_RANGE, fv);
    CHECK(fv[0] == 1.0f && fv[1] == GL_LINE_WIDTH_MAX);
    /* the line stipple: LINE_STIPPLE = pattern << 8 | factor - 1, the
     * factor clamped to [1, 256]; an all-ones pattern stipples nothing */
    G(LineStipple)(0, 0x0f0f);
    G(GetIntegerv)(GL_LINE_STIPPLE_REPEAT, iv);
    CHECK(iv[0] == 1);
    G(LineStipple)(300, 0x0f0f);
    G(GetIntegerv)(GL_LINE_STIPPLE_REPEAT, iv);
    G(GetIntegerv)(GL_LINE_STIPPLE_PATTERN, iv + 1);
    CHECK(iv[0] == 256 && iv[1] == 0x0f0f);
    G(Enable)(GL_LINE_STIPPLE);
    draw();
    CHECK(m3(NV50_3D_LINE_STIPPLE_ENABLE) == 1 && m3(NV50_3D_LINE_STIPPLE) == (0x0f0fu << 8 | 255u));
    G(LineStipple)(3, 0xffff);
    draw();
    CHECK(m3(NV50_3D_LINE_STIPPLE_ENABLE) == 0);
    G(LineStipple)(3, 0x1234);
    draw();
    CHECK(m3(NV50_3D_LINE_STIPPLE_ENABLE) == 1 && m3(NV50_3D_LINE_STIPPLE) == (0x1234u << 8 | 2u));
    G(Disable)(GL_LINE_STIPPLE);
    draw();
    CHECK(m3(NV50_3D_LINE_STIPPLE_ENABLE) == 0);
    G(Begin)(GL_LINES);
    G(LineStipple)(1, 1);
    G(End)();
    CHECK(G(GetError)() == GL_INVALID_OPERATION);
    /* the logic operation: GL's numbers, blending off while it is on */
    G(Enable)(GL_BLEND);
    G(LogicOp)(GL_XOR);
    G(Enable)(GL_COLOR_LOGIC_OP);
    draw();
    CHECK(m3(NV50_3D_BLEND_ENABLE(0)) == 0 && m3(NV50_3D_LOGIC_OP_ENABLE) == 1 && m3(NV50_3D_LOGIC_OP) == 0x1506);
    G(LogicOp)(0x1510);
    CHECK(G(GetError)() == GL_INVALID_ENUM);
    G(LogicOp)(GL_SET);
    G(GetIntegerv)(GL_LOGIC_OP_MODE, iv);
    draw();
    CHECK(iv[0] == GL_SET && m3(NV50_3D_LOGIC_OP) == 0x150f);
    G(Disable)(GL_COLOR_LOGIC_OP);
    draw();
    CHECK(m3(NV50_3D_BLEND_ENABLE(0)) == 1 && m3(NV50_3D_LOGIC_OP_ENABLE) == 0);
    G(Disable)(GL_BLEND);
    G(LogicOp)(GL_COPY);
    /* the polygon stipple: unpacked as a GL_BITMAP image, packed back the
     * same; the hardware's row i is GL's row (47 - i) mod 32 on this
     * drawable, each word the row's bytes in memory order */
    for (i = 0; i < 32; i++) {
        pat[4 * i] = (GLubyte)i;
        pat[4 * i + 1] = (GLubyte)(0x80 | i);
        pat[4 * i + 2] = (GLubyte)~i;
        pat[4 * i + 3] = 0x5a;
    }
    G(PolygonStipple)(pat);
    G(Enable)(GL_POLYGON_STIPPLE);
    fake_log_reset(&F);
    draw();
    CHECK(m3(NV50_3D_POLYGON_STIPPLE_ENABLE) == 1 && fake_count(&F, S3, NV50_3D_POLYGON_STIPPLE_PATTERN(0)) == 1);
    for (i = 0; i < 32; i++) {
        u32 r = (47u - i) & 31u;
        CHECK(m3(NV50_3D_POLYGON_STIPPLE_PATTERN(i)) == (r | (0x80u | r) << 8 | (u32)(GLubyte)~r << 16 | 0x5au << 24));
    }
    fake_log_reset(&F);
    draw();
    CHECK(fake_count(&F, S3, NV50_3D_POLYGON_STIPPLE_PATTERN(0)) == 0);   /* sent once a change */
    memset(back, 0, sizeof back);
    G(GetPolygonStipple)(back);
    CHECK(!memcmp(back, pat, 128));
    /* unpack: row length 40, skip 1 row and 3 pixels, alignment 8, LSB
     * first: row i's bit j at bit 3 + j of the row's 8 bytes */
    memset(pat, 0, sizeof pat);
    for (i = 0; i < 32; i++)
        for (j = 0; j < 32; j++)
            if ((i * 7 + j * 3) % 5 == 0) pat[(i + 1) * 8 + (3 + j) / 8] |= (GLubyte)(1u << ((3 + j) & 7));
    /* the store as WP3's glPixelStorei will set it (pixel.c refuses all
     * but the alignment until then) */
    C->unpack.row_length = 40;
    C->unpack.skip_rows = 1;
    C->unpack.skip_pixels = 3;
    C->unpack.alignment = 8;
    C->unpack.lsb_first = GL_TRUE;
    G(PolygonStipple)(pat);
    for (i = 0; i < 32; i++)
        for (j = 0; j < 32; j++)
            CHECK(((C->st.poly_stipple[i] >> (31 - j)) & 1u) == ((i * 7 + j * 3) % 5 == 0));
    memset(&C->unpack, 0, sizeof C->unpack);
    C->unpack.alignment = 4;
    /* pack: alignment 1, rows of 40 bits (5 bytes), LSB first, 4 pixels skipped;
     * the bits around the image kept */
    memset(back, 0xee, sizeof back);
    C->pack.alignment = 1;
    C->pack.row_length = 40;
    C->pack.lsb_first = GL_TRUE;
    C->pack.skip_pixels = 4;
    G(GetPolygonStipple)(back);
    for (i = 0; i < 32; i++)
        for (j = 0; j < 32; j++)
            CHECK(((back[i * 5 + (4 + j) / 8] >> ((4 + j) & 7)) & 1u) == ((i * 7 + j * 3) % 5 == 0));
    CHECK((back[0] & 0x0f) == 0x0e && back[32 * 5] == 0xee);
    memset(&C->pack, 0, sizeof C->pack);
    C->pack.alignment = 4;
    G(Disable)(GL_POLYGON_STIPPLE);
    CHECK(G(GetError)() == GL_NO_ERROR);
    /* edge flags: none sent in fill mode, nor for strips; in line mode the
     * vertices as index runs with EDGEFLAG between them, 1 again after */
    G(Begin)(GL_TRIANGLES);
    G(EdgeFlag)(GL_TRUE); G(Vertex2f)(0, 0);
    G(EdgeFlag)(GL_FALSE); G(Vertex2f)(4, 0);
    G(EdgeFlag)(GL_TRUE); G(Vertex2f)(0, 4);
    fake_log_reset(&F);
    G(End)();
    CHECK(edge_writes(ev, &nidx) == 0 && fake_count(&F, S3, NV50_3D_VERTEX_BUFFER_FIRST) == 1);
    G(PolygonMode)(GL_BACK, GL_LINE);
    G(Begin)(GL_TRIANGLES);
    G(EdgeFlag)(GL_TRUE); G(Vertex2f)(0, 0);
    G(EdgeFlag)(GL_FALSE); G(Vertex2f)(4, 0);
    G(EdgeFlagv)(&yes);
    G(Vertex2f)(0, 4);
    G(EdgeFlag)(GL_FALSE);
    fake_log_reset(&F);
    G(End)();
    n = edge_writes(ev, &nidx);
    CHECK(n == 2 && ev[0] == 0 && ev[1] == 1 && nidx == 3 && F.draw.n == 3);
    CHECK(fake_count(&F, S3, NV50_3D_VERTEX_BUFFER_FIRST) == 0);
    CHECK(F.draw.index[1] == F.draw.index[0] + 1 && F.draw.index[2] == F.draw.index[0] + 2);
    G(GetIntegerv)(GL_EDGE_FLAG, iv);
    CHECK(iv[0] == GL_FALSE && G(GetError)() == GL_NO_ERROR);
    /* every flag FALSE: one run; a strip has no flags */
    G(Begin)(GL_QUADS);
    for (i = 0; i < 8; i++) G(Vertex2f)((GLfloat)i, (GLfloat)(i & 2));
    fake_log_reset(&F);
    G(End)();
    n = edge_writes(ev, &nidx);
    CHECK(n == 2 && ev[0] == 0 && ev[1] == 1 && nidx == 8 && F.draw.n == 8);
    G(Begin)(GL_TRIANGLE_STRIP);
    for (i = 0; i < 4; i++) G(Vertex2f)((GLfloat)i, (GLfloat)(i & 1));
    fake_log_reset(&F);
    G(End)();
    CHECK(edge_writes(ev, &nidx) == 0 && F.draw.n == 4);
    G(EdgeFlag)(GL_TRUE);
    /* arrays: the edge flag array by glDrawArrays, glDrawElements and
     * glArrayElement, the current flag where it is off */
    {
        static const GLfloat v[12] = { 0, 0, 4, 0, 4, 4, 0, 4, 8, 0, 8, 4 };
        static const GLboolean ef[6] = { 1, 1, 0, 1, 0, 0 };
        static const GLushort ix[6] = { 5, 4, 1, 0, 2, 3 };
        G(VertexPointer)(2, GL_FLOAT, 0, v);
        G(EdgeFlagPointer)(0, ef);
        G(EnableClientState)(GL_VERTEX_ARRAY);
        G(EnableClientState)(GL_EDGE_FLAG_ARRAY);
        fake_log_reset(&F);
        G(DrawArrays)(GL_TRIANGLES, 0, 6);
        n = edge_writes(ev, &nidx);
        CHECK(n == 4 && ev[0] == 0 && ev[1] == 1 && ev[2] == 0 && ev[3] == 1 && nidx == 6 && F.draw.n == 6);
        for (i = 0; i < 6; i++) CHECK(F.draw.index[i] == i && F.draw.attr[i][0][0] == v[2 * i]);
        fake_log_reset(&F);
        G(DrawElements)(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, ix);
        n = edge_writes(ev, &nidx);     /* flags 0 0 1 1 0 1 */
        CHECK(n == 4 && ev[0] == 0 && ev[1] == 1 && ev[2] == 0 && ev[3] == 1 && nidx == 6 && F.draw.n == 6);
        for (i = 0; i < 6; i++) CHECK(F.draw.attr[i][0][0] == v[2 * ix[i]] && F.draw.attr[i][0][1] == v[2 * ix[i] + 1]);
        G(PolygonMode)(GL_BACK, GL_FILL);
        fake_log_reset(&F);
        G(DrawArrays)(GL_TRIANGLES, 0, 6);
        CHECK(edge_writes(ev, &nidx) == 0 && nidx == 0);
        G(PolygonMode)(GL_FRONT, GL_POINT);
        G(DisableClientState)(GL_EDGE_FLAG_ARRAY);
        G(EdgeFlag)(GL_FALSE);
        fake_log_reset(&F);
        G(DrawArrays)(GL_TRIANGLES, 0, 3);
        n = edge_writes(ev, &nidx);
        CHECK(n == 2 && ev[0] == 0 && ev[1] == 1 && F.draw.n == 3);
        G(EdgeFlag)(GL_TRUE);
        fake_log_reset(&F);
        G(DrawArrays)(GL_TRIANGLES, 0, 3);
        CHECK(edge_writes(ev, &nidx) == 0 && fake_count(&F, S3, NV50_3D_VERTEX_BUFFER_FIRST) == 1);
        G(EnableClientState)(GL_EDGE_FLAG_ARRAY);
        G(Begin)(GL_TRIANGLES);
        G(ArrayElement)(2);             /* takes its flag (2.8) */
        G(ArrayElement)(1);
        G(ArrayElement)(4);
        fake_log_reset(&F);
        G(End)();
        n = edge_writes(ev, &nidx);
        CHECK(n == 4 && ev[0] == 0 && ev[1] == 1 && ev[2] == 0 && ev[3] == 1 && F.draw.n == 3);
        G(GetIntegerv)(GL_EDGE_FLAG, iv);
        CHECK(iv[0] == GL_FALSE);
        G(EdgeFlag)(GL_TRUE);
        G(DisableClientState)(GL_EDGE_FLAG_ARRAY);
        G(DisableClientState)(GL_VERTEX_ARRAY);
        G(PolygonMode)(GL_FRONT_AND_BACK, GL_FILL);
    }
    /* wide and smooth lines and points: up to the reported ranges' tops */
    G(LineWidth)(7.0f);
    G(PointSize)(5.5f);
    G(Enable)(GL_LINE_SMOOTH);
    G(Enable)(GL_POINT_SMOOTH);
    draw();
    CHECK(f3(NV50_3D_LINE_WIDTH) == 7.0f && f3(NV50_3D_POINT_SIZE) == 5.5f);
    CHECK(m3(NV50_3D_LINE_SMOOTH_ENABLE) == 1 && m3(NV50_3D_POINT_SMOOTH_ENABLE) == 1);
    G(Enable)(GL_POLYGON_SMOOTH);
    draw();
    CHECK(m3(NV50_3D_POLYGON_SMOOTH_ENABLE) == 1);
    G(Disable)(GL_POLYGON_SMOOTH);
    G(LineWidth)(20.0f);
    G(PointSize)(100.0f);
    draw();
    CHECK(f3(NV50_3D_LINE_WIDTH) == GL_LINE_WIDTH_MAX && f3(NV50_3D_POINT_SIZE) == GL_POINT_SIZE_TOP);
    G(LineWidth)(1.0f);
    G(PointSize)(1.0f);
    /* the stencil clear under a partial write mask: a quad with GL_REPLACE
     * of the clear value under the mask, no colour, the colour cleared by
     * CLEAR_BUFFERS beside it (M7: the clear writes every stencil bit) */
    G(StencilMask)(0x3c);
    G(ClearStencil)(0x1a5);
    G(Enable)(GL_BLEND);
    G(Enable)(GL_CULL_FACE);
    G(CullFace)(GL_FRONT_AND_BACK);
    fake_log_reset(&F);
    G(Clear)(GL_STENCIL_BUFFER_BIT | GL_COLOR_BUFFER_BIT);
    G(Flush)();
    CHECK(fake_count(&F, S3, NV50_3D_CLEAR_BUFFERS) == 1 && nth(NV50_3D_CLEAR_BUFFERS, 0) ==
          (NV50_3D_CLEAR_BUFFERS_R | NV50_3D_CLEAR_BUFFERS_G | NV50_3D_CLEAR_BUFFERS_B | NV50_3D_CLEAR_BUFFERS_A));
    CHECK(F.draw.prim == GL_QUADS && F.draw.n == 4 && nth(NV50_3D_COLOR_MASK(0), 0) == 0);
    CHECK(nth(NV50_3D_STENCIL_ENABLE, 0) == 1 && nth(NV50_3D_STENCIL_FRONT_OP_ZPASS, 0) == GL_REPLACE &&
          nth(NV50_3D_STENCIL_FRONT_FUNC_FUNC, 0) == GL_ALWAYS && nth(NV50_3D_STENCIL_FRONT_FUNC_REF, 0) == 0xa5 &&
          nth(NV50_3D_STENCIL_FRONT_MASK, 0) == 0x3c && nth(NV50_3D_CULL_FACE_ENABLE, 0) == 0 &&
          nth(NV50_3D_BLEND_ENABLE(0), 0) == 0);
    draw();                             /* the program's state again */
    CHECK(m3(NV50_3D_STENCIL_ENABLE) == 0 && m3(NV50_3D_COLOR_MASK(0)) == 0x1111 && m3(NV50_3D_CULL_FACE_ENABLE) == 1 &&
          m3(NV50_3D_BLEND_ENABLE(0)) == 1);
    G(Disable)(GL_BLEND);
    G(Disable)(GL_CULL_FACE);
    G(CullFace)(GL_BACK);
    G(StencilMask)(~0u);
    fake_log_reset(&F);
    G(Clear)(GL_STENCIL_BUFFER_BIT);
    G(Flush)();
    CHECK(fake_count(&F, S3, NV50_3D_CLEAR_BUFFERS) == 1 && nth(NV50_3D_CLEAR_BUFFERS, 0) == NV50_3D_CLEAR_BUFFERS_S);
    G(ClearStencil)(0);
    CHECK(G(GetError)() == GL_NO_ERROR && F.bad_headers == 0);
    teardown();
    /* forced FSAA: no point and line smoothing (st_atom_rasterizer.c) */
    setup_fsaa = 4;
    CHECK(setup(64, 48, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    G(Enable)(GL_LINE_SMOOTH);
    G(Enable)(GL_POINT_SMOOTH);
    G(Enable)(GL_POLYGON_SMOOTH);
    draw();
    CHECK(D->ms == 4 && m3(NV50_3D_LINE_SMOOTH_ENABLE) == 0 && m3(NV50_3D_POINT_SMOOTH_ENABLE) == 0 &&
          m3(NV50_3D_POLYGON_SMOOTH_ENABLE) == 0);
    teardown();
    setup_fsaa = 0;
    setup_opts = 0;
}

/* docs/history/plans/gl14-plan.md WP1: GL 1.4's blending and stencil wrap, under
 * GL_OPT_EXT_TEST (the pending rows in force, as gl-gpu runs them) and at
 * GL 1.3 without them: the factors of table 4.1 on each side, the
 * equations, the queries, and what hwstate.c sends (Mesa's
 * nv50_blend_state_create, nv50_validate_blend_colour; ONE, ONE under MIN
 * and MAX as st_atom_blend.c) */
#define X(name) ((gl_pfn_##name)gl_ext_table[GL_X_##name])
static void wp1(void)
{
    static const GLenum fac[15] = { GL_ZERO, GL_ONE, GL_SRC_COLOR, GL_ONE_MINUS_SRC_COLOR, GL_DST_COLOR,
                                    GL_ONE_MINUS_DST_COLOR, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA,
                                    GL_ONE_MINUS_DST_ALPHA, GL_CONSTANT_COLOR, GL_ONE_MINUS_CONSTANT_COLOR,
                                    GL_CONSTANT_ALPHA, GL_ONE_MINUS_CONSTANT_ALPHA, GL_SRC_ALPHA_SATURATE };
    static const GLenum eqs[5] = { GL_FUNC_ADD, GL_MIN, GL_MAX, GL_FUNC_SUBTRACT, GL_FUNC_REVERSE_SUBTRACT };
    GLint iv[6];
    GLfloat fv[4];
    u32 i, k;
    setup_opts = GL_OPT_EXT_TEST;
    CHECK(setup(64, 48, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    /* every factor as each of the four, alone (the others the initial ones) */
    for (i = 0; i < 15; i++)
        for (k = 0; k < 4; k++) {
            GLenum f[4] = { GL_ONE, GL_ZERO, GL_ONE, GL_ZERO };
            int ok = !(fac[i] == GL_SRC_ALPHA_SATURATE && (k & 1));
            f[k] = fac[i];
            X(BlendFuncSeparate)(f[0], f[1], f[2], f[3]);
            CHECKF(G(GetError)() == (ok ? GL_NO_ERROR : GL_INVALID_ENUM), "factor 0x%x as %u", fac[i], k);
            if (k < 2) {
                G(BlendFunc)(k ? GL_ONE : fac[i], k ? fac[i] : GL_ZERO);
                CHECKF(G(GetError)() == (ok ? GL_NO_ERROR : GL_INVALID_ENUM), "glBlendFunc 0x%x as %u", fac[i], k);
            }
        }
    X(BlendFuncSeparate)(GL_ONE, GL_ZERO, 0x1234, GL_ZERO);
    CHECK(G(GetError)() == GL_INVALID_ENUM);
    for (i = 0; i < 5; i++) {
        X(BlendEquation)(eqs[i]);
        G(GetIntegerv)(GL_BLEND_EQUATION, iv);
        CHECK(G(GetError)() == GL_NO_ERROR && iv[0] == (GLint)eqs[i]);
    }
    X(BlendEquationEXT)(GL_BLEND_EQUATION);
    CHECK(G(GetError)() == GL_INVALID_ENUM);
    X(BlendEquationEXT)(GL_LOGIC_OP);   /* GL_EXT_blend_logic_op's: not offered */
    CHECK(G(GetError)() == GL_INVALID_ENUM);
    G(GetIntegerv)(GL_BLEND_EQUATION, iv);
    CHECK(iv[0] == GL_FUNC_REVERSE_SUBTRACT);
    /* the state and the methods */
    G(Enable)(GL_BLEND);
    X(BlendFuncSeparateEXT)(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ZERO);
    X(BlendColorEXT)(0.25f, 0.5f, 2.0f, -1.0f);
    G(GetIntegerv)(GL_BLEND_SRC, iv);
    G(GetIntegerv)(GL_BLEND_DST, iv + 1);
    G(GetIntegerv)(GL_BLEND_SRC_RGB, iv + 2);
    G(GetIntegerv)(GL_BLEND_DST_RGB, iv + 3);
    G(GetIntegerv)(GL_BLEND_SRC_ALPHA, iv + 4);
    G(GetIntegerv)(GL_BLEND_DST_ALPHA, iv + 5);
    CHECK(iv[0] == GL_SRC_ALPHA && iv[1] == GL_ONE_MINUS_SRC_ALPHA && iv[2] == GL_SRC_ALPHA &&
          iv[3] == GL_ONE_MINUS_SRC_ALPHA && iv[4] == GL_ONE && iv[5] == GL_ZERO);
    G(GetFloatv)(GL_BLEND_COLOR, fv);
    CHECK(G(GetError)() == GL_NO_ERROR && fv[0] == 0.25f && fv[1] == 0.5f && fv[2] == 1.0f && fv[3] == 0.0f);
    draw();
    CHECK(m3(NV50_3D_BLEND_ENABLE(0)) == 1 && m3(NV50_3D_BLEND_EQUATION_RGB) == 0x800b &&
          m3(NV50_3D_BLEND_EQUATION_ALPHA) == 0x800b);
    CHECK(m3(NV50_3D_BLEND_FUNC_SRC_RGB) == 0x4302 && m3(NV50_3D_BLEND_FUNC_DST_RGB) == 0x4303 &&
          m3(NV50_3D_BLEND_FUNC_SRC_ALPHA) == 0x4001 && m3(NV50_3D_BLEND_FUNC_DST_ALPHA) == 0x4000);
    CHECK(f3(NV50_3D_BLEND_COLOR(0)) == 0.25f && f3(NV50_3D_BLEND_COLOR(1)) == 0.5f &&
          f3(NV50_3D_BLEND_COLOR(2)) == 1.0f && f3(NV50_3D_BLEND_COLOR(3)) == 0.0f);
    /* the constant factors and squaring: 0x4000 | GL's number */
    X(BlendFuncSeparate)(GL_CONSTANT_COLOR, GL_ONE_MINUS_CONSTANT_ALPHA, GL_SRC_COLOR, GL_DST_COLOR);
    X(BlendEquation)(GL_FUNC_ADD);
    draw();
    CHECK(m3(NV50_3D_BLEND_EQUATION_RGB) == 0x8006 && m3(NV50_3D_BLEND_FUNC_SRC_RGB) == 0xc001 &&
          m3(NV50_3D_BLEND_FUNC_DST_RGB) == 0xc004 && m3(NV50_3D_BLEND_FUNC_SRC_ALPHA) == 0x4300 &&
          m3(NV50_3D_BLEND_FUNC_DST_ALPHA) == 0x4306);
    /* MIN and MAX: ONE, ONE whatever the factors */
    X(BlendEquation)(GL_MAX);
    draw();
    CHECK(m3(NV50_3D_BLEND_EQUATION_RGB) == 0x8008 && m3(NV50_3D_BLEND_EQUATION_ALPHA) == 0x8008 &&
          m3(NV50_3D_BLEND_FUNC_SRC_RGB) == 0x4001 && m3(NV50_3D_BLEND_FUNC_DST_RGB) == 0x4001 &&
          m3(NV50_3D_BLEND_FUNC_SRC_ALPHA) == 0x4001 && m3(NV50_3D_BLEND_FUNC_DST_ALPHA) == 0x4001);
    /* glBlendFunc sets both pairs */
    X(BlendEquation)(GL_FUNC_ADD);
    G(BlendFunc)(GL_DST_ALPHA, GL_ONE);
    G(GetIntegerv)(GL_BLEND_SRC_ALPHA, iv);
    G(GetIntegerv)(GL_BLEND_DST_ALPHA, iv + 1);
    CHECK(iv[0] == GL_DST_ALPHA && iv[1] == GL_ONE);
    draw();
    CHECK(m3(NV50_3D_BLEND_FUNC_SRC_ALPHA) == 0x4304 && m3(NV50_3D_BLEND_FUNC_DST_ALPHA) == 0x4001);
    G(Disable)(GL_BLEND);
    /* stencil wrap: GL's numbers through */
    G(Enable)(GL_STENCIL_TEST);
    G(StencilOp)(GL_INCR_WRAP, GL_DECR_WRAP, GL_INCR_WRAP);
    CHECK(G(GetError)() == GL_NO_ERROR);
    draw();
    CHECK(m3(NV50_3D_STENCIL_FRONT_OP_FAIL) == 0x8507 && m3(NV50_3D_STENCIL_FRONT_OP_ZFAIL) == 0x8508 &&
          m3(NV50_3D_STENCIL_FRONT_OP_ZPASS) == 0x8507);
    G(StencilOp)(GL_KEEP, GL_DECR_WRAP + 1, GL_KEEP);
    CHECK(G(GetError)() == GL_INVALID_ENUM);
    G(GetIntegerv)(GL_STENCIL_PASS_DEPTH_FAIL, iv);
    CHECK(iv[0] == GL_DECR_WRAP);
    G(Disable)(GL_STENCIL_TEST);
    CHECK(F.bad_headers == 0);
    teardown();
    /* at 1.3 without the rows: GL 1.1's tables, glBlendFunc's alone; the
     * entries refuse what their rows bring (called through the table, as
     * a list compiled under the rows would) */
    setup_opts = 0;
    CHECK(setup(64, 48, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    if (!gl_has_blend_color() && !gl_has_blend_minmax() && !gl_has_stencil_wrap()) {
        CHECK(gl_drv_get_proc("glBlendColorEXT") == NULL && gl_drv_get_proc("glBlendEquation") == NULL &&
              gl_drv_get_proc("glBlendFuncSeparateEXT") == NULL);
        G(BlendFunc)(GL_CONSTANT_COLOR, GL_ZERO);
        CHECK(G(GetError)() == GL_INVALID_ENUM);
        X(BlendEquation)(GL_MIN);
        CHECK(G(GetError)() == GL_INVALID_ENUM);
        X(BlendEquation)(GL_FUNC_ADD);
        CHECK(G(GetError)() == GL_NO_ERROR);
        G(GetIntegerv)(GL_BLEND_EQUATION, iv);
        CHECK(G(GetError)() == GL_INVALID_ENUM);
        G(GetFloatv)(GL_BLEND_COLOR, fv);
        CHECK(G(GetError)() == GL_INVALID_ENUM);
        G(GetIntegerv)(GL_BLEND_SRC_RGB, iv);
        CHECK(G(GetError)() == GL_INVALID_ENUM);
    }
    teardown();
}

/* docs/history/plans/gl14-plan.md WP4: GL 1.4's point parameters (3.3) under
 * GL_OPT_EXT_TEST and at 1.3 without their rows: the values and their
 * refusals, POINT_SIZE as the size clamped to [min, max] and the range
 * (hwstate.c), and the attenuation's program (ffmap.c, D3): a PSIZE output
 * for a draw that makes points (GL_POINTS, polygon mode GL_POINT), none
 * for lines or filled polygons; the point constants */
static void wp4(void)
{
    static const GLfloat att[3] = { 0.5f, 0.25f, 0.125f }, one[3] = { 1.0f, 0.0f, 0.0f };
    static GLfloat k[256][4];
    GLfloat fv[4];
    GLint iv[3];
    setup_opts = GL_OPT_EXT_TEST;
    CHECK(setup(64, 48, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    CHECK(gl_has_point_param());
    G(GetFloatv)(GL_POINT_SIZE_MIN, fv);
    G(GetFloatv)(GL_POINT_SIZE_MAX, fv + 1);
    G(GetFloatv)(GL_POINT_FADE_THRESHOLD_SIZE, fv + 2);
    CHECK(G(GetError)() == GL_NO_ERROR && fv[0] == 0.0f && fv[1] == GL_POINT_SIZE_TOP && fv[2] == 1.0f);
    G(GetIntegerv)(GL_POINT_DISTANCE_ATTENUATION, iv);
    CHECK(iv[0] == 1 && iv[1] == 0 && iv[2] == 0);
    /* the refusals change nothing */
    X(PointParameterf)(GL_POINT_SIZE_MIN, -1.0f);
    CHECK(G(GetError)() == GL_INVALID_VALUE);
    fv[0] = -1e-30f;
    X(PointParameterfv)(GL_POINT_FADE_THRESHOLD_SIZE, fv);
    CHECK(G(GetError)() == GL_INVALID_VALUE);
    X(PointParameterf)(GL_POINT_DISTANCE_ATTENUATION, 2.0f);
    CHECK(G(GetError)() == GL_INVALID_ENUM);
    X(PointParameteri)(GL_POINT_DISTANCE_ATTENUATION, 2);
    CHECK(G(GetError)() == GL_INVALID_ENUM);
    X(PointParameterfEXT)(GL_POINT_SIZE, 2.0f);
    CHECK(G(GetError)() == GL_INVALID_ENUM);
    X(PointParameterfv)(GL_POINT_SIZE_MIN, NULL);
    CHECK(G(GetError)() == GL_NO_ERROR);
    CHECK(C->st.point_min == 0.0f && C->st.point_fade == 1.0f && C->st.point_atten[0] == 1.0f);
    /* the i forms through a float copy */
    iv[0] = 3; iv[1] = 2; iv[2] = 1;
    X(PointParameteriv)(GL_POINT_DISTANCE_ATTENUATION, iv);
    X(PointParameteri)(GL_POINT_SIZE_MAX, 9);
    CHECK(G(GetError)() == GL_NO_ERROR && C->st.point_atten[0] == 3.0f && C->st.point_atten[1] == 2.0f &&
          C->st.point_atten[2] == 1.0f && C->st.point_max == 9.0f);
    X(PointParameterfvARB)(GL_POINT_DISTANCE_ATTENUATION_ARB, one);
    X(PointParameterfARB)(GL_POINT_SIZE_MAX_ARB, GL_POINT_SIZE_TOP);
    /* attenuation (1, 0, 0): POINT_SIZE is the size within [min, max] and the range; no program size */
    G(PointSize)(12.0f);
    X(PointParameterf)(GL_POINT_SIZE_MIN, 2.5f);
    X(PointParameterf)(GL_POINT_SIZE_MAX, 7.0f);
    draw();
    CHECK(f3(NV50_3D_POINT_SIZE) == 7.0f && C->src_points == 0 && gl_scr.vp->info.vp_psize_slot == SH_NV50_SLOT_NONE);
    G(PointSize)(1.0f);
    draw();
    CHECK(f3(NV50_3D_POINT_SIZE) == 2.5f);
    X(PointParameterf)(GL_POINT_SIZE_MIN, 80.0f);
    X(PointParameterf)(GL_POINT_SIZE_MAX, 100.0f);
    draw();
    CHECK(f3(NV50_3D_POINT_SIZE) == GL_POINT_SIZE_TOP);
    X(PointParameterf)(GL_POINT_SIZE_MIN, 0.0f);
    X(PointParameterf)(GL_POINT_SIZE_MAX, 0.25f);
    G(PointSize)(5.0f);
    draw();
    CHECK(f3(NV50_3D_POINT_SIZE) == 1.0f);
    X(PointParameterf)(GL_POINT_SIZE_MAX, GL_POINT_SIZE_TOP);
    /* attenuation: points take the program's size, its constants (size, lo, hi), (a, b, c, 1) */
    X(PointParameterfv)(GL_POINT_DISTANCE_ATTENUATION, att);
    X(PointParameterf)(GL_POINT_SIZE_MIN, 3.0f);
    draw();
    CHECK(C->src_points == 1 && gl_scr.vp->info.vp_psize_slot != SH_NV50_SLOT_NONE);
    gl_ffmap_vs_constants(C, k, 256);
    CHECK(k[FFVS_C_POINT][0] == 5.0f && k[FFVS_C_POINT][1] == 3.0f && k[FFVS_C_POINT][2] == GL_POINT_SIZE_TOP);
    CHECK(k[FFVS_C_POINTSCALE][0] == 0.5f && k[FFVS_C_POINTSCALE][1] == 0.25f && k[FFVS_C_POINTSCALE][2] == 0.125f &&
          k[FFVS_C_POINTSCALE][3] == 1.0f);
    /* a line has no program size; a triangle in polygon mode GL_POINT has */
    G(Begin)(GL_LINES);
    G(Vertex2f)(0.0f, 0.0f);
    G(Vertex2f)(1.0f, 1.0f);
    G(End)();
    G(Flush)();
    CHECK(C->src_points == 0 && gl_scr.vp->info.vp_psize_slot == SH_NV50_SLOT_NONE);
    G(PolygonMode)(GL_BACK, GL_POINT);
    G(Begin)(GL_TRIANGLES);
    G(Vertex2f)(0.0f, 0.0f);
    G(Vertex2f)(1.0f, 0.0f);
    G(Vertex2f)(0.0f, 1.0f);
    G(End)();
    G(Flush)();
    CHECK(C->src_points == 1 && gl_scr.vp->info.vp_psize_slot != SH_NV50_SLOT_NONE);
    G(PolygonMode)(GL_FRONT_AND_BACK, GL_FILL);
    G(Begin)(GL_TRIANGLES);
    G(Vertex2f)(0.0f, 0.0f);
    G(Vertex2f)(1.0f, 0.0f);
    G(Vertex2f)(0.0f, 1.0f);
    G(End)();
    G(Flush)();
    CHECK(C->src_points == 0 && gl_scr.vp->info.vp_psize_slot == SH_NV50_SLOT_NONE);
    /* arrays */
    {
        static const GLfloat v[6] = { 0, 0, 1, 0, 0, 1 };
        G(VertexPointer)(2, GL_FLOAT, 0, v);
        G(EnableClientState)(GL_VERTEX_ARRAY);
        G(DrawArrays)(GL_POINTS, 0, 3);
        G(Flush)();
        CHECK(C->src_points == 1 && gl_scr.vp->info.vp_psize_slot != SH_NV50_SLOT_NONE);
        G(DrawArrays)(GL_TRIANGLES, 0, 3);
        G(Flush)();
        CHECK(C->src_points == 0);
        G(DisableClientState)(GL_VERTEX_ARRAY);
    }
    /* GL_POINT_BIT brings the four back, the program's constants with them */
    G(PushAttrib)(GL_POINT_BIT);
    X(PointParameterfv)(GL_POINT_DISTANCE_ATTENUATION, one);
    X(PointParameterf)(GL_POINT_SIZE_MIN, 0.0f);
    X(PointParameterf)(GL_POINT_FADE_THRESHOLD_SIZE, 4.0f);
    draw();
    CHECK(C->src_points == 0);
    G(PopAttrib)();
    CHECK(C->st.point_min == 3.0f && C->st.point_fade == 1.0f && C->st.point_atten[2] == 0.125f &&
          (C->dirty & GL_D_VSCONST));
    draw();
    CHECK(C->src_points == 1);
    X(PointParameterfv)(GL_POINT_DISTANCE_ATTENUATION, one);
    X(PointParameterf)(GL_POINT_SIZE_MIN, 0.0f);
    G(PointSize)(1.0f);
    CHECK(G(GetError)() == GL_NO_ERROR && F.bad_headers == 0);
    teardown();
    /* at 1.3 without the rows: refused, not answered */
    setup_opts = 0;
    CHECK(setup(64, 48, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    if (!gl_has_point_param()) {
        CHECK(gl_drv_get_proc("glPointParameterfEXT") == NULL && gl_drv_get_proc("glPointParameterfARB") == NULL &&
              gl_drv_get_proc("glPointParameterf") == NULL);
        X(PointParameterf)(GL_POINT_SIZE_MIN, 2.0f);
        CHECK(G(GetError)() == GL_INVALID_ENUM && C->st.point_min == 0.0f);
        X(PointParameterfv)(GL_POINT_DISTANCE_ATTENUATION, att);
        CHECK(G(GetError)() == GL_INVALID_ENUM && C->st.point_atten[0] == 1.0f);
        G(GetFloatv)(GL_POINT_SIZE_MAX, fv);
        CHECK(G(GetError)() == GL_INVALID_ENUM);
        G(GetFloatv)(GL_POINT_DISTANCE_ATTENUATION, fv);
        CHECK(G(GetError)() == GL_INVALID_ENUM);
    }
    teardown();
}
#undef X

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
    /* GL 1.1's errors while neither GL_NV_blend_square, GL_EXT_stencil_wrap,
     * GL_SGIS_generate_mipmap nor 1.4 is reported; taken (and put back)
     * while they are (docs/history/plans/gl14-plan.md V14) */
    G(BlendFunc)(GL_SRC_COLOR, GL_ZERO);   /* not a source factor in GL 1.1 */
    CHECK(G(GetError)() == (gl_has_blend_square() ? GL_NO_ERROR : GL_INVALID_ENUM));
    G(BlendFunc)(GL_ONE, GL_DST_COLOR);    /* not a destination factor */
    CHECK(G(GetError)() == (gl_has_blend_square() ? GL_NO_ERROR : GL_INVALID_ENUM));
    G(BlendFunc)(GL_ONE, GL_ZERO);
    G(StencilOp)(GL_KEEP, 0x8507, GL_KEEP); /* INCR_WRAP is not GL 1.1 */
    CHECK(G(GetError)() == (gl_has_stencil_wrap() ? GL_NO_ERROR : GL_INVALID_ENUM));
    G(StencilOp)(GL_KEEP, GL_KEEP, GL_KEEP);
    G(LineWidth)(0.0f);
    CHECK(G(GetError)() == GL_INVALID_VALUE);
    G(PixelStorei)(GL_PACK_ALIGNMENT, 3);
    CHECK(G(GetError)() == GL_INVALID_VALUE);
    G(Scissor)(0, 0, -1, 1);
    CHECK(G(GetError)() == GL_INVALID_VALUE);
    G(Hint)(GL_FOG_HINT, GL_ZERO);
    CHECK(G(GetError)() == GL_INVALID_ENUM);
    G(Hint)(0x8192, GL_NICEST);         /* GL_GENERATE_MIPMAP_HINT_SGIS: no GL 1.1 target */
    CHECK(G(GetError)() == (gl_has_genmip() ? GL_NO_ERROR : GL_INVALID_ENUM));
    if (gl_has_genmip()) G(Hint)(0x8192, GL_DONT_CARE);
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
    /* the caps drawn: no "not implemented" line (gl_int.h GLC_UNDRAWN) */
    {
        u32 lines = F.lines;
        /* every cap from GLC_FIRST_UNIMPL on is drawn by now (WP4, WP5, WP6):
         * none logs (GL_LINE_STIPPLE logged until WP5 drew it) */
        static const GLenum drawn[6] = { GL_LINE_STIPPLE, GL_POLYGON_STIPPLE, GL_POLYGON_SMOOTH, GL_COLOR_LOGIC_OP,
                                         GL_TEXTURE_1D, GL_AUTO_NORMAL };
        for (i = 0; i < 6; i++) {
            G(Enable)(drawn[i]);
            CHECK(G(GetError)() == GL_NO_ERROR && G(IsEnabled)(drawn[i]) == GL_TRUE);
            G(Disable)(drawn[i]);
        }
        G(Enable)(GL_LIGHTING);
        CHECK(G(GetError)() == GL_NO_ERROR && G(IsEnabled)(GL_LIGHTING) == GL_TRUE && F.lines == lines);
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
    G(PointSize)(70.0f);
    G(LineWidth)(12.0f);
    draw();
    CHECK(m3(NV50_3D_POLYGON_OFFSET_FILL_ENABLE) == 1 && m3(NV50_3D_POLYGON_OFFSET_LINE_ENABLE) == 0);
    CHECK(f3(NV50_3D_POLYGON_OFFSET_FACTOR) == -1.0f && f3(NV50_3D_POLYGON_OFFSET_UNITS) == -2.0f);
    CHECK(f3(NV50_3D_POINT_SIZE) == GL_POINT_SIZE_TOP && f3(NV50_3D_LINE_WIDTH) == GL_LINE_WIDTH_MAX);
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
        dd.width = 20; dd.height = 10; dd.color = GL_DRV_COLOR_BGRA8; dd.depth_bits = 24; dd.stencil_bits = 8; dd.samples = 0;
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
    /* docs/history/plans/gl11-plan.md WP0: the evaluator map enables (their own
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
    wp5();
    wp1();
    wp4();
    return done("test_gl_state");
}
