/* SPDX-License-Identifier: MIT */
/*
 * scenes_list.c - the scenes of display lists (docs/history/plans/gl11-plan.md 5,
 * WP1; GL 1.1 5.4): `lists` (compile, compile-execute, nested, nesting,
 * calllists, state, texture, arrays, redefine, delete, in-begin, errors;
 * share is gltest's: it needs two contexts). Written against the GL API
 * and judged against scenes.c's model (scenes_int.h): a list draws
 * rectangles, and where they are and in which colour says what ran.
 *
 * The scenes use the list names 1 .. LMAX, which gls_reset_list deletes
 * before every scene (lists/undefined of scenes.c counts on names that
 * are no lists).
 */
#include "scenes_int.h"

#define LMAX 4096

/* glColor of palette colour ci, then glRectf */
static void rect(struct gls *e, int ci, int x0, int y0, int x1, int y1)
{
    double c[4];
    GLubyte b[4];
    gls_colour_of(ci, c, b);
    gls_col(e, b);
    e->gl.Rectf((GLfloat)x0, (GLfloat)y0, (GLfloat)x1, (GLfloat)y1);
}

/* the model's rectangle of palette colour ci, clipped to the drawable */
static void m_rect(struct gls *e, int ci, int x0, int y0, int x1, int y1)
{
    double c[4];
    GLubyte b[4];
    gls_colour_of(ci, c, b);
    if (x1 > e->w) x1 = e->w;
    if (y1 > e->h) y1 = e->h;
    if (x0 < x1 && y0 < y1) gls_m_rect(e, x0, y0, x1, y1, c);
}

static void set_colour(struct gls *e, int ci)
{
    double c[4];
    GLubyte b[4];
    gls_colour_of(ci, c, b);
    gls_col(e, b);
}

/* ------------------------------------------------------------ compile, compile-execute */

/* GL_COMPILE: the commands are saved, none is executed (the colour, the
 * matrix and the picture stay); the list is one from glEndList on. Called,
 * its commands run with the state of the call and leave theirs: called
 * twice, the list that moves the origin draws at two places, and the
 * colour it set is the current one after it. */
static void s_lists_compile(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLint iv[4] = { -1, -1, -1, -1 };
    GLboolean during, after;
    gls_clear_to(e, 0, 0, 0, 255);
    set_colour(e, 1);
    g->NewList(1, GL_COMPILE);
    g->GetIntegerv(GL_LIST_INDEX, &iv[0]);
    g->GetIntegerv(GL_LIST_MODE, &iv[1]);
    during = g->IsList(1);
    rect(e, 2, 2, 2, 12, 10);
    g->Translatef(14.0f, 0.0f, 0.0f);
    g->EndList();
    after = g->IsList(1);
    g->GetIntegerv(GL_LIST_INDEX, &iv[2]);
    g->GetIntegerv(GL_LIST_MODE, &iv[3]);
    gls_say(e, iv[0] == 1 && iv[1] == GL_COMPILE && iv[2] == 0 && iv[3] == 0 && !during && after,
            "GL_LIST_INDEX, GL_LIST_MODE and glIsList while a list is compiled and after",
            "index %d, mode %x, then %d, %x; glIsList %d, then %d", iv[0], iv[1], iv[2], iv[3], during, after);
    g->Rectf(2.0f, 14.0f, 12.0f, 22.0f);        /* the colour and the origin of before the list */
    m_rect(e, 1, 2, 14, 12, 22);
    gls_check(e, "GL_COMPILE executes nothing");
    g->CallList(1);
    g->CallList(1);
    m_rect(e, 2, 2, 2, 12, 10);
    m_rect(e, 2, 16, 2, 26, 10);
    g->Rectf(2.0f, 26.0f, 12.0f, 34.0f);        /* the list's colour, the origin it left: 28 to the right */
    m_rect(e, 2, 30, 26, 40, 34);
    gls_check(e, "called twice: the commands run with the state of the call and leave theirs");
    gls_expect_error(e, GL_NO_ERROR, "compiling and calling");
}

/* GL_COMPILE_AND_EXECUTE: the commands run as they are given, and the
 * list holds them */
static void s_lists_compile_execute(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLint mode = 0;
    gls_clear_to(e, 0, 0, 0, 255);
    g->NewList(2, GL_COMPILE_AND_EXECUTE);
    g->GetIntegerv(GL_LIST_MODE, &mode);
    rect(e, 3, 4, 4, 14, 12);
    g->Translatef(0.0f, 14.0f, 0.0f);
    rect(e, 4, 4, 4, 14, 12);
    g->EndList();
    m_rect(e, 3, 4, 4, 14, 12);
    m_rect(e, 4, 4, 18, 14, 26);
    gls_check(e, "executed while it is compiled");
    gls_say(e, mode == GL_COMPILE_AND_EXECUTE, "GL_LIST_MODE", "%x", mode);
    g->LoadIdentity();
    g->Translatef(20.0f, 0.0f, 0.0f);
    g->CallList(2);
    m_rect(e, 3, 24, 4, 34, 12);
    m_rect(e, 4, 24, 18, 34, 26);
    gls_check(e, "and compiled: called at another place");
    gls_expect_error(e, GL_NO_ERROR, "GL_COMPILE_AND_EXECUTE");
}

/* ------------------------------------------------------------ nested, nesting */

/* lists that call lists: a glyph (a square, then the origin moves on), a
 * word of three glyphs in two colours, a page of words under
 * glPushMatrix/glPopMatrix */
static void s_lists_nested(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    double c[4];
    GLubyte a[4], b[4];
    int k;
    gls_colour_of(1, c, a);
    gls_colour_of(2, c, b);
    g->NewList(1, GL_COMPILE);
    g->Rectf(0.0f, 0.0f, 6.0f, 6.0f);
    g->Translatef(8.0f, 0.0f, 0.0f);
    g->EndList();
    g->NewList(2, GL_COMPILE);
    gls_col(e, a);
    g->CallList(1);
    gls_col(e, b);
    g->CallList(1);
    g->CallList(1);
    g->EndList();
    g->NewList(3, GL_COMPILE);
    g->PushMatrix();
    g->Translatef(2.0f, 2.0f, 0.0f);
    g->CallList(2);
    g->PopMatrix();
    g->PushMatrix();
    g->Translatef(2.0f, 12.0f, 0.0f);
    g->CallList(2);
    g->CallList(2);
    g->PopMatrix();
    g->EndList();
    gls_clear_to(e, 0, 0, 0, 255);
    g->CallList(3);
    for (k = 0; k < 3; k++) m_rect(e, k ? 2 : 1, 2 + 8 * k, 2, 8 + 8 * k, 8);
    for (k = 0; k < 6; k++) m_rect(e, k % 3 ? 2 : 1, 2 + 8 * k, 12, 8 + 8 * k, 18);
    g->Rectf(50.0f, 30.0f, 56.0f, 36.0f);       /* the matrix is back, the colour is the last glyph's */
    m_rect(e, 2, 50, 30, 56, 36);
    gls_check(e, "three levels of lists");
    gls_expect_error(e, GL_NO_ERROR, "nested lists");
}

/* GL_MAX_LIST_NESTING (at least 64): list k draws cell k and calls list
 * k + 1. From list 1 the first GL_MAX_LIST_NESTING lists run and the next
 * call is ignored (5.4); from list 5 all of them run. */
static void s_lists_nesting(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLint n = 0;
    int k;
    g->GetIntegerv(GL_MAX_LIST_NESTING, &n);
    if (g->GetError() != GL_NO_ERROR) {
        gls_note(e, "GL_MAX_LIST_NESTING not reported yet (caps.c pending): 64 taken");
        n = 64;
    } else {
        gls_say(e, n >= 64, "GL_MAX_LIST_NESTING", "%d", n);
    }
    if (n < 1 || n > 150) {
        gls_note(e, "GL_MAX_LIST_NESTING %d: more cells than the drawable has, not drawn", n);
        return;
    }
#define CELL_X(k) (((k) - 1) % 16 * 4)
#define CELL_Y(k) (((k) - 1) / 16 * 4)
    for (k = 1; k <= n + 4; k++) {
        g->NewList((GLuint)k, GL_COMPILE);
        rect(e, k % 5 + 1, CELL_X(k), CELL_Y(k), CELL_X(k) + 3, CELL_Y(k) + 3);
        g->CallList((GLuint)k + 1);
        g->EndList();
    }
    gls_clear_to(e, 0, 0, 0, 255);
    g->CallList(1);
    for (k = 1; k <= n; k++) m_rect(e, k % 5 + 1, CELL_X(k), CELL_Y(k), CELL_X(k) + 3, CELL_Y(k) + 3);
    gls_check(e, "GL_MAX_LIST_NESTING lists deep, the next call ignored");
    g->CallList(5);
    for (k = n + 1; k <= n + 4; k++) m_rect(e, k % 5 + 1, CELL_X(k), CELL_Y(k), CELL_X(k) + 3, CELL_Y(k) + 3);
    gls_check(e, "from the fifth list: to the last");
    gls_expect_error(e, GL_NO_ERROR, "the nesting limit");
}

/* ------------------------------------------------------------ calllists */

/* glyph k's colour: the lists 200 + k for k = 1 .. 4, 0x101 and 0x102 */
static int glyph_colour(unsigned k)
{
    return k == 0x101 ? 5 : k == 0x102 ? 6 : (int)k;
}

/* glCallLists in each of its ten types with glListBase (5.4, table 5.2):
 * a row of glyphs for each. Names that are no lists are passed over. A
 * compiled glCallLists has its names copied; the base is the one of the
 * run. */
static void s_lists_calllists(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLbyte sb[4] = { -2, -1, 0, 1 };                               /* base 203 */
    static GLubyte ub[5] = { 4, 9, 3, 2, 1 };                                   /* 9: no list */
    static const GLshort ss[3] = { -257, -1, 0 };                               /* base 200 + 0x102 */
    static const GLushort us[3] = { 0x101, 1, 0x102 };
    static const GLint si[3] = { -1, 0, 255 };                                  /* base 202 */
    static const GLuint ui[3] = { 2, 0x102, 4 };
    static const GLfloat fl[3] = { 1.0f, 3.0f, 2.0f };
    static const GLubyte b2[6] = { 0, 3, 1, 1, 1, 2 };
    static const GLubyte b3[9] = { 0, 0, 2, 0, 1, 1, 0, 0, 4 };
    static const GLubyte b4[12] = { 0, 0, 0, 1, 0, 1, 2, 0, 0, 0, 0, 3 };       /* 0x10200: no list */
    static const struct { GLenum type; GLuint base; GLsizei n; const void *names; unsigned glyph[4]; } row[10] = {
        { GL_BYTE, 203, 4, sb, { 1, 2, 3, 4 } },
        { GL_UNSIGNED_BYTE, 200, 5, ub, { 4, 3, 2, 1 } },
        { GL_SHORT, 200 + 0x102, 3, ss, { 1, 0x101, 0x102, 0 } },
        { GL_UNSIGNED_SHORT, 200, 3, us, { 0x101, 1, 0x102, 0 } },
        { GL_INT, 202, 3, si, { 1, 2, 0x101, 0 } },
        { GL_UNSIGNED_INT, 200, 3, ui, { 2, 0x102, 4, 0 } },
        { GL_FLOAT, 200, 3, fl, { 1, 3, 2, 0 } },
        { GL_2_BYTES, 200, 3, b2, { 3, 0x101, 0x102, 0 } },
        { GL_3_BYTES, 200, 3, b3, { 2, 0x101, 4, 0 } },
        { GL_4_BYTES, 200, 3, b4, { 1, 3, 0, 0 } },
    };
    static const unsigned glyphs[6] = { 1, 2, 3, 4, 0x101, 0x102 };
    GLint base = -1;
    unsigned r, k;
    for (k = 0; k < 6; k++) {
        g->NewList(200 + glyphs[k], GL_COMPILE);
        rect(e, glyph_colour(glyphs[k]), 0, 0, 3, 3);
        g->Translatef(4.0f, 0.0f, 0.0f);
        g->EndList();
    }
    gls_clear_to(e, 0, 0, 0, 255);
    for (r = 0; r < 10; r++) {
        int x = 1, y = 1 + 4 * (int)r;
        g->LoadIdentity();
        g->Translatef((GLfloat)x, (GLfloat)y, 0.0f);
        g->ListBase(row[r].base);
        g->CallLists(row[r].n, row[r].type, row[r].names);
        for (k = 0; k < 4 && row[r].glyph[k]; k++, x += 4) m_rect(e, glyph_colour(row[r].glyph[k]), x, y, x + 3, y + 3);
    }
    gls_check(e, "the ten types, each with its base");
    /* compiled: glListBase is a command of the list, the names are the list's own copy */
    g->NewList(300, GL_COMPILE);
    g->ListBase(200);
    g->CallLists(5, GL_UNSIGNED_BYTE, ub);
    g->EndList();
    ub[0] = ub[2] = ub[3] = ub[4] = 9;
    g->ListBase(0);
    g->LoadIdentity();
    g->Translatef(1.0f, 41.0f, 0.0f);
    g->CallList(300);
    ub[0] = 4; ub[2] = 3; ub[3] = 2; ub[4] = 1;
    for (k = 0; k < 4; k++) m_rect(e, 4 - (int)k, 1 + 4 * (int)k, 41, 4 + 4 * (int)k, 44);
    gls_check(e, "glCallLists and glListBase in a list");
    g->GetIntegerv(GL_LIST_BASE, &base);
    gls_say(e, base == 200, "GL_LIST_BASE after the list set it", "%d", base);
    gls_expect_error(e, GL_NO_ERROR, "glCallLists");
}

/* ------------------------------------------------------------ state */

/* State set by lists: enables, the scissor box, the colour mask, a clip
 * plane (a v form with doubles, transformed when the list runs). Nothing
 * of it is set while the lists are compiled. */
static void s_lists_state(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLdouble plane[4] = { 1.0, 0.0, 0.0, -24.0 };      /* x >= 24 */
    static const double white[4] = { 1, 1, 1, 1 }, magenta[4] = { 1, 0, 1, 1 };
    GLboolean before, on, off;
    g->NewList(1, GL_COMPILE);
    g->Enable(GL_SCISSOR_TEST);
    g->Scissor(10, 6, 20, 12);
    g->ColorMask(GL_TRUE, GL_FALSE, GL_TRUE, GL_TRUE);
    g->EndList();
    g->NewList(2, GL_COMPILE);
    g->Disable(GL_SCISSOR_TEST);
    g->ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    g->EndList();
    g->NewList(3, GL_COMPILE);
    g->ClipPlane(GL_CLIP_PLANE0, plane);
    g->Enable(GL_CLIP_PLANE0);
    g->EndList();
    before = g->IsEnabled(GL_SCISSOR_TEST);
    gls_clear_to(e, 0, 0, 0, 255);
    g->Color4ub(255, 255, 255, 255);
    g->CallList(1);
    on = g->IsEnabled(GL_SCISSOR_TEST);
    g->Rectf(4.0f, 2.0f, 40.0f, 22.0f);
    gls_m_rect(e, 10, 6, 30, 18, magenta);
    g->CallList(2);
    off = g->IsEnabled(GL_SCISSOR_TEST);
    g->Rectf(4.0f, 26.0f, 20.0f, 34.0f);
    gls_m_rect(e, 4, 26, 20, 34, white);
    g->CallList(3);
    g->Rectf(14.0f, 36.0f, 40.0f, 44.0f);
    gls_m_rect(e, 24, 36, 40, 44, white);
    g->Disable(GL_CLIP_PLANE0);
    gls_check(e, "the scissor box, the colour mask and a clip plane set by lists");
    gls_say(e, !before && on && !off, "glIsEnabled(GL_SCISSOR_TEST) after compiling, after the lists",
            "%d, then %d, then %d", before, on, off);
    gls_expect_error(e, GL_NO_ERROR, "state in lists");
}

/* ------------------------------------------------------------ texture */

static struct mt ta, tb;

/* palette texels, opaque */
static void texels(struct mt *t, int n, int seed)
{
    double c[4];
    int j;
    for (j = 0; j < n; j++) gls_colour_of(seed + j, c, &t->tx[0][j * 4]);
}

/* Textures in lists: glTexImage2D and glTexSubImage2D keep their image as
 * it is unpacked when the list is compiled (rows of 6 and 3 bytes under
 * an alignment of 4; the client's copy and the alignment change before
 * the list runs), parameters and the environment are commands like any
 * other, and a texture is bound by its name when the list runs: the list
 * that draws shows whatever image the name has then. */
static void s_lists_texture(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const double white[4] = { 1, 1, 1, 1 };
    GLubyte img[16], sub[8];
    GLuint name = 310;
    int x, y, k;
    gls_mt_init(&ta, 2, 2, MB_RGB);
    gls_mt_init(&tb, 2, 2, MB_RGB);
    ta.minf = ta.magf = tb.minf = tb.magf = GL_NEAREST;
    texels(&ta, 4, 1);
    texels(&tb, 4, 7);
    for (y = 0; y < 2; y++)
        for (x = 0; x < 2; x++)
            for (k = 0; k < 3; k++) img[y * 8 + x * 3 + k] = ta.tx[0][(y * 2 + x) * 4 + k];
    g->NewList(10, GL_COMPILE);
    g->BindTexture(GL_TEXTURE_2D, name);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 2, 2, 0, GL_RGB, GL_UNSIGNED_BYTE, img);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->EndList();
    g->NewList(11, GL_COMPILE);
    g->Enable(GL_TEXTURE_2D);
    g->BindTexture(GL_TEXTURE_2D, name);
    gls_tquad(e, 2, 2, 10, 10, 0, 0, 1, 1);
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->Disable(GL_TEXTURE_2D);
    g->EndList();
    /* column 1 of the texture: two rows of one texel, 3 bytes in rows of 4 */
    texels(&tb, 2, 11);
    for (y = 0; y < 2; y++)
        for (k = 0; k < 3; k++) sub[y * 4 + k] = tb.tx[0][y * 4 + k];
    g->NewList(12, GL_COMPILE);
    g->BindTexture(GL_TEXTURE_2D, name);
    g->TexSubImage2D(GL_TEXTURE_2D, 0, 1, 0, 1, 2, GL_RGB, GL_UNSIGNED_BYTE, sub);
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->EndList();
    for (k = 0; k < 16; k++) img[k] = 0x55;
    for (k = 0; k < 8; k++) sub[k] = 0xaa;
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    gls_clear_to(e, 0, 0, 0, 255);
    g->Color4ub(255, 255, 255, 255);
    g->CallList(10);
    g->CallList(11);
    gls_m_tquad(e, &ta, 2, 2, 10, 10, 0, 0, 1, 1, -2, GL_REPLACE, white, white, NULL, 2);
    gls_check(e, "an image compiled into a list, drawn by another");
    for (y = 0; y < 2; y++)
        for (k = 0; k < 4; k++) ta.tx[0][(y * 2 + 1) * 4 + k] = tb.tx[0][y * 4 + k];
    g->CallList(12);
    g->Translatef(12.0f, 0.0f, 0.0f);
    g->CallList(11);
    gls_m_tquad(e, &ta, 14, 2, 22, 10, 0, 0, 1, 1, -2, GL_REPLACE, white, white, NULL, 2);
    gls_check(e, "a sub-image compiled into a list");
    /* the name's image replaced outside the lists */
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    texels(&tb, 4, 7);
    g->BindTexture(GL_TEXTURE_2D, name);
    gls_tex_upload(e, &tb, 0, GL_RGB, GL_RGB);
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->Translatef(12.0f, 0.0f, 0.0f);
    g->CallList(11);
    gls_m_tquad(e, &tb, 26, 2, 34, 10, 0, 0, 1, 1, -2, GL_REPLACE, white, white, NULL, 2);
    gls_check(e, "the texture is bound by name when the list runs");
    gls_expect_error(e, GL_NO_ERROR, "textures in lists");
    g->DeleteTextures(1, &name);
}

/* ------------------------------------------------------------ arrays */

/* Vertex arrays in lists (2.8): glDrawArrays, glDrawElements and
 * glArrayElement compile the values the arrays have then; the lists draw
 * them after the arrays changed and were disabled. Under
 * GL_COMPILE_AND_EXECUTE the draw also happens at once. */
static void s_lists_arrays(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static GLfloat v[12][2];
    static GLubyte cb[12][4];
    static const GLubyte idx[8] = { 4, 5, 6, 7, 0, 1, 2, 3 };
    double c[4];
    int q, k;
    for (q = 0; q < 3; q++)
        for (k = 0; k < 4; k++) {
            v[q * 4 + k][0] = (GLfloat)(2 + 12 * q + (k == 1 || k == 2 ? 8 : 0));
            v[q * 4 + k][1] = (GLfloat)(2 + (k >= 2 ? 8 : 0));
            gls_colour_of(q + 1, c, cb[q * 4 + k]);
        }
    g->EnableClientState(GL_VERTEX_ARRAY);
    g->EnableClientState(GL_COLOR_ARRAY);
    g->VertexPointer(2, GL_FLOAT, 0, v);
    g->ColorPointer(4, GL_UNSIGNED_BYTE, 0, cb);
    g->NewList(1, GL_COMPILE);
    g->DrawArrays(GL_QUADS, 0, 12);
    g->EndList();
    g->NewList(2, GL_COMPILE);
    g->Translatef(0.0f, 12.0f, 0.0f);
    g->DrawElements(GL_QUADS, 8, GL_UNSIGNED_BYTE, idx);
    g->EndList();
    g->NewList(3, GL_COMPILE);
    g->Translatef(0.0f, 12.0f, 0.0f);
    g->Begin(GL_QUADS);
    for (k = 8; k < 12; k++) g->ArrayElement(k);
    g->End();
    g->EndList();
    gls_clear_to(e, 0, 0, 0, 255);
    g->NewList(4, GL_COMPILE_AND_EXECUTE);
    g->Translatef(0.0f, 12.0f, 0.0f);
    g->DrawArrays(GL_QUADS, 4, 4);
    g->EndList();
    m_rect(e, 2, 14, 14, 22, 22);
    gls_check(e, "GL_COMPILE_AND_EXECUTE draws from the arrays at once");
    for (q = 0; q < 12; q++) {
        v[q][0] = v[q][1] = 30.0f;
        cb[q][0] = cb[q][1] = cb[q][2] = cb[q][3] = 255;
    }
    g->DisableClientState(GL_VERTEX_ARRAY);
    g->DisableClientState(GL_COLOR_ARRAY);
    g->LoadIdentity();
    gls_clear_to(e, 0, 0, 0, 255);
    g->CallList(1);
    for (q = 0; q < 3; q++) m_rect(e, q + 1, 2 + 12 * q, 2, 10 + 12 * q, 10);
    g->CallList(2);
    for (q = 0; q < 2; q++) m_rect(e, q + 1, 2 + 12 * q, 14, 10 + 12 * q, 22);
    g->CallList(3);
    m_rect(e, 3, 26, 26, 34, 34);
    g->CallList(4);
    m_rect(e, 2, 14, 38, 22, 46);
    gls_check(e, "the arrays' values of when the lists were compiled");
    gls_expect_error(e, GL_NO_ERROR, "arrays in lists");
}

/* ------------------------------------------------------------ redefine, delete */

/* A list defined again: lists that call it by name run the new one. Until
 * glEndList the name has the old definition, which is what a call
 * compiled and executed meanwhile runs; afterwards that call is the list
 * calling itself, which the nesting limit ends (each level draws one
 * square further up). */
static void s_lists_redefine(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    int d;
    g->NewList(1, GL_COMPILE);
    rect(e, 1, 2, 2, 10, 10);
    g->EndList();
    g->NewList(2, GL_COMPILE);
    g->PushMatrix();
    g->Translatef(12.0f, 0.0f, 0.0f);
    g->CallList(1);
    g->PopMatrix();
    g->EndList();
    gls_clear_to(e, 0, 0, 0, 255);
    g->CallList(2);
    m_rect(e, 1, 14, 2, 22, 10);
    gls_check(e, "a list called by another");
    gls_clear_to(e, 0, 0, 0, 255);
    g->NewList(1, GL_COMPILE_AND_EXECUTE);
    rect(e, 2, 30, 2, 38, 10);
    g->Translatef(0.0f, 12.0f, 0.0f);
    g->CallList(1);                             /* the old list 1 */
    g->EndList();
    m_rect(e, 2, 30, 2, 38, 10);
    m_rect(e, 1, 2, 14, 10, 22);
    gls_check(e, "the old definition until glEndList");
    g->LoadIdentity();
    gls_clear_to(e, 0, 0, 0, 255);
    g->CallList(2);                             /* 12 to the right: the new list 1, which calls itself */
    for (d = 0; d < 64 && 2 + 12 * d < e->h; d++) m_rect(e, 2, 42, 2 + 12 * d, 50, 10 + 12 * d);
    g->Rectf(2.0f, 2.0f, 10.0f, 10.0f);         /* the matrix is back (list 2 pops it) */
    m_rect(e, 2, 2, 2, 10, 10);
    gls_check(e, "the new definition through the list that calls it");
    gls_expect_error(e, GL_NO_ERROR, "redefinition");
}

/* glGenLists (names in a row that are no lists, made empty lists),
 * glDeleteLists (names that are no lists are passed over), glIsList */
static void s_lists_delete(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    GLuint n, m, zero;
    GLboolean a, b, c;
    int k;
    zero = g->GenLists(0);
    n = g->GenLists(3);
    a = (GLboolean)(n && g->IsList(n) && g->IsList(n + 1) && g->IsList(n + 2));
    gls_say(e, a && !zero, "glGenLists(3): three empty lists; glGenLists(0)", "names from %u, lists %d; %u", n, a, zero);
    gls_clear_to(e, 0, 0, 0, 255);
    g->CallList(n);                             /* empty: nothing */
    for (k = 0; k < 3; k++) {
        g->NewList(n + (GLuint)k, GL_COMPILE);
        rect(e, k + 1, 2 + 12 * k, 2, 10 + 12 * k, 10);
        g->EndList();
    }
    g->DeleteLists(n + 1, 1);
    a = g->IsList(n);
    b = g->IsList(n + 1);
    c = g->IsList(n + 2);
    gls_say(e, a && !b && c, "glIsList after glDeleteLists of the middle one", "%d %d %d", a, b, c);
    for (k = 0; k < 3; k++) g->CallList(n + (GLuint)k);
    m_rect(e, 1, 2, 2, 10, 10);
    m_rect(e, 3, 26, 2, 34, 10);
    gls_check(e, "a deleted list draws nothing");
    m = g->GenLists(2);                         /* the one free name between the two is not a range of two */
    gls_say(e, m && m != n && m + 1 != n && m != n + 2 && m + 1 != n + 2 && g->IsList(m) && g->IsList(m + 1),
            "glGenLists(2) beside lists in use", "names from %u (lists %u and %u)", m, n, n + 2);
    g->DeleteLists(n, 0);
    a = g->IsList(n);
    g->DeleteLists(n, 3);                       /* n + 1 is no list: passed over */
    g->DeleteLists(m, 2);
    b = (GLboolean)(g->IsList(n) || g->IsList(n + 2) || g->IsList(m) || g->IsList(m + 1));
    gls_say(e, a && !b, "glDeleteLists of no names, then of the ranges", "%d, then %d", a, b);
    for (k = 0; k < 3; k++) g->CallList(n + (GLuint)k);
    gls_check(e, "nothing drawn after the lists are deleted");
    gls_expect_error(e, GL_NO_ERROR, "glGenLists, glDeleteLists, glIsList");
}

/* ------------------------------------------------------------ in-begin, errors */

/* Between glBegin and glEnd: glCallList and glCallLists are allowed (a
 * list supplies vertices and a colour); a list with a whole primitive is
 * called outside. glNewList, glGenLists, glIsList, glDeleteLists and
 * glListBase there are GL_INVALID_OPERATION. */
static void s_lists_in_begin(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLubyte one[1] = { 1 };
    GLuint n;
    GLint base = -1;
    GLboolean is;
    g->NewList(1, GL_COMPILE);
    g->Vertex2f(12.0f, 2.0f);
    set_colour(e, 2);
    g->Vertex2f(12.0f, 10.0f);
    g->EndList();
    g->NewList(2, GL_COMPILE);
    set_colour(e, 3);
    g->Begin(GL_QUADS);
    g->Vertex2f(20.0f, 2.0f);
    g->Vertex2f(28.0f, 2.0f);
    g->Vertex2f(28.0f, 10.0f);
    g->Vertex2f(20.0f, 10.0f);
    g->End();
    g->EndList();
    gls_clear_to(e, 0, 0, 0, 255);
    g->ShadeModel(GL_FLAT);                     /* the quad has its last vertex's colour: the list's */
    set_colour(e, 1);
    g->Begin(GL_QUADS);
    g->Vertex2f(2.0f, 2.0f);
    g->CallList(1);
    g->Vertex2f(2.0f, 10.0f);
    g->End();
    m_rect(e, 2, 2, 2, 12, 10);
    g->Translatef(0.0f, 12.0f, 0.0f);
    set_colour(e, 1);
    g->Begin(GL_QUADS);
    g->Vertex2f(2.0f, 2.0f);
    g->CallLists(1, GL_UNSIGNED_BYTE, one);
    g->Vertex2f(2.0f, 10.0f);
    g->End();
    m_rect(e, 2, 2, 14, 12, 22);
    g->CallList(2);
    m_rect(e, 3, 20, 14, 28, 22);
    g->ShadeModel(GL_SMOOTH);
    gls_expect_error(e, GL_NO_ERROR, "glCallList and glCallLists between glBegin and glEnd");
    gls_check(e, "vertices from a list inside a primitive, a primitive inside a list");
    g->Begin(GL_POINTS);
    g->NewList(5, GL_COMPILE);
    g->End();
    gls_expect_error(e, GL_INVALID_OPERATION, "glNewList between glBegin and glEnd");
    g->EndList();
    gls_expect_error(e, GL_INVALID_OPERATION, "glEndList then: no list was begun");
    g->Begin(GL_POINTS);
    n = g->GenLists(1);
    g->End();
    gls_expect_error(e, GL_INVALID_OPERATION, "glGenLists between glBegin and glEnd");
    gls_say(e, n == 0, "... and it gives no name", "%u", n);
    g->Begin(GL_POINTS);
    is = g->IsList(1);
    g->End();
    gls_expect_error(e, GL_INVALID_OPERATION, "glIsList between glBegin and glEnd");
    g->Begin(GL_POINTS);
    g->DeleteLists(1, 1);
    g->End();
    gls_expect_error(e, GL_INVALID_OPERATION, "glDeleteLists between glBegin and glEnd");
    is = g->IsList(1);
    gls_say(e, is, "... and the list is still one", "%d", is);
    g->Begin(GL_POINTS);
    g->ListBase(5);
    g->End();
    gls_expect_error(e, GL_INVALID_OPERATION, "glListBase between glBegin and glEnd");
    g->GetIntegerv(GL_LIST_BASE, &base);
    gls_say(e, base == 0, "... and the base is unchanged", "%d", base);
}

/* The list commands' errors (5.4), and what happens to commands given
 * while a list is compiled: an error of a compiled command is raised when
 * the list runs, not when it is compiled; the commands that are not
 * compiled (glPixelStore, the queries, glGenLists, glIsList,
 * glDeleteLists) run at once. */
static void s_lists_errors(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLfloat four[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    GLint v = -1, idx = -1;
    GLuint n;
    GLboolean blend, is, was;
    g->NewList(0, GL_COMPILE);
    gls_expect_error(e, GL_INVALID_VALUE, "glNewList of name 0");
    g->NewList(1, 0x1234);
    gls_expect_error(e, GL_INVALID_ENUM, "glNewList of an unknown mode");
    g->EndList();
    gls_expect_error(e, GL_INVALID_OPERATION, "glEndList without glNewList");
    n = g->GenLists(-1);
    gls_expect_error(e, GL_INVALID_VALUE, "glGenLists of a range -1");
    gls_say(e, n == 0, "... and it gives no name", "%u", n);
    g->DeleteLists(1, -1);
    gls_expect_error(e, GL_INVALID_VALUE, "glDeleteLists of a range -1");
    gls_clear_to(e, 0, 0, 0, 255);
    g->NewList(1, GL_COMPILE);
    g->NewList(2, GL_COMPILE);
    gls_expect_error(e, GL_INVALID_OPERATION, "glNewList while a list is compiled");
    g->GetIntegerv(GL_LIST_INDEX, &idx);
    rect(e, 1, 2, 2, 10, 10);
    g->Scissor(0, 0, -1, -1);                   /* compiled: GL_INVALID_VALUE when it runs */
    g->Fogfv(0x1234, four);
    g->Enable(GL_BLEND);
    blend = g->IsEnabled(GL_BLEND);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 2);     /* not compiled */
    g->GetIntegerv(GL_UNPACK_ALIGNMENT, &v);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    n = g->GenLists(1);
    is = g->IsList(n);
    g->DeleteLists(n, 1);
    was = g->IsList(n);
    gls_expect_error(e, GL_NO_ERROR, "commands with errors while they are compiled");
    g->Disable(GL_BLEND);
    g->EndList();
    gls_say(e, idx == 1, "the first list goes on after the refused glNewList", "GL_LIST_INDEX %d", idx);
    gls_say(e, !blend && v == 2, "glEnable is compiled, glPixelStore and the queries run", "glIsEnabled %d, alignment %d",
            blend, v);
    gls_say(e, n != 0 && is && !was, "glGenLists, glIsList, glDeleteLists run while a list is compiled",
            "name %u, a list %d, then %d", n, is, was);
    is = g->IsList(2);
    gls_say(e, !is, "the refused name is no list", "%d", is);
    gls_check(e, "nothing drawn while compiling");
    g->CallList(1);
    m_rect(e, 1, 2, 2, 10, 10);
    gls_expect_error(e, GL_INVALID_VALUE, "the compiled glScissor's error when the list runs");
    g->CallList(1);
    gls_check(e, "the list's other commands run");
    gls_expect_error(e, GL_INVALID_VALUE, "... and again at each run");
    g->NewList(3, GL_COMPILE);
    g->Fogfv(0x1234, four);
    g->EndList();
    gls_expect_error(e, GL_NO_ERROR, "a v form with an unknown parameter while it is compiled");
    g->CallList(3);
    gls_expect_error(e, GL_INVALID_ENUM, "... and when the list runs");
}

const struct gls_scene gls_scenes_list[] = {
    { "lists", "compile", s_lists_compile },
    { "lists", "compile-execute", s_lists_compile_execute },
    { "lists", "nested", s_lists_nested },
    { "lists", "nesting", s_lists_nesting },
    { "lists", "calllists", s_lists_calllists },
    { "lists", "state", s_lists_state },
    { "lists", "texture", s_lists_texture },
    { "lists", "arrays", s_lists_arrays },
    { "lists", "redefine", s_lists_redefine },
    { "lists", "delete", s_lists_delete },
    { "lists", "in-begin", s_lists_in_begin },
    { "lists", "errors", s_lists_errors },
    { NULL, NULL, NULL },
};

/* before every scene: no list is being compiled, the base is 0, the
 * scenes' names are no lists */
void gls_reset_list(struct gls *e)
{
    GLint index = 0;
    e->gl.GetIntegerv(GL_LIST_INDEX, &index);
    if (index) e->gl.EndList();
    e->gl.ListBase(0);
    e->gl.DeleteLists(1, LMAX);
}
