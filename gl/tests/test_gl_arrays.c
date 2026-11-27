/* SPDX-License-Identifier: MIT */
/* test_gl_arrays.c - vertex arrays (arrays.c) end to end over the fake's
 * vertex fetch (fake.h fake_draw): for every array format and type GL
 * 1.1 allows for positions, colours and texture coordinates, packed and
 * strided, through glDrawArrays, glDrawElements with each index type,
 * glDrawRangeElements and glArrayElement, each vertex the hardware would
 * fetch against what GL says the vertex is (a reference written here from
 * 2.8 and table 2.6, not from arrays.c); the constants of arrays that are
 * off, glInterleavedArrays' fourteen formats, the state queries and
 * errors, GL_EXT_compiled_vertex_array's locked copies (made once, reused,
 * made again when the pointer changes, the ring goes round or an index
 * leaves the range; the arrays enabled after the lock copied every draw),
 * draws too large for the ring drawn in pieces, and GL 1.4's multiple
 * draws; GL 1.4's secondary colour and fog coordinate arrays
 * (docs/history/plans/gl14-plan.md WP5, H7): every type and stride of table 2.4,
 * three unsigned bytes and floats fetched as they are (8_8_8 UNORM, 32
 * FLOAT) where aligned, the rest converted, the current values where an
 * array is off, glArrayElement, glInterleavedArrays turning them off, the
 * queries and refusals. */
#include "gltest.h"
#include "ir/ir.h"
#include <math.h>

#define S3 NV50_SUBCH_3D
#define X(name) ((gl_pfn_##name)gl_ext_table[GL_X_##name])

static GLenum err(void)
{
    GLenum e = G(GetError)();
    while (G(GetError)() != GL_NO_ERROR) { }
    return e;
}

/* the hardware attribute of a vertex program input, -1: not read */
static s32 hw_of(u32 sem, u32 idx)
{
    u32 k;
    if (!gl_scr.vp) return -1;
    for (k = 0; k < gl_scr.vp->info.ninput; k++)
        if (gl_scr.vp->info.in[k].sem == sem && gl_scr.vp->info.in[k].sem_index == idx) return (s32)gl_scr.vp->info.in[k].hw;
    return -1;
}

/* a 2 x 2 texture on unit u, enabled: the program reads TEXCOORDu */
static void tex_on(u32 u, int on)
{
    static const u8 px[16] = { 255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255 };
    X(ActiveTextureARB)(GL_TEXTURE0_ARB + u);
    G(BindTexture)(GL_TEXTURE_2D, 50 + u);
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    G(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    if (on) G(Enable)(GL_TEXTURE_2D);
    else G(Disable)(GL_TEXTURE_2D);
    X(ActiveTextureARB)(GL_TEXTURE0_ARB);
}

/* ------------------------------------------------------------ the reference */

static u32 tsize(GLenum t)
{
    switch (t) {
    case GL_BYTE: case GL_UNSIGNED_BYTE: return 1;
    case GL_SHORT: case GL_UNSIGNED_SHORT: return 2;
    case GL_DOUBLE: return 8;
    }
    return 4;
}

static void put(u8 *p, GLenum t, double v)
{
    switch (t) {
    case GL_BYTE: { GLbyte x = (GLbyte)v; memcpy(p, &x, 1); break; }
    case GL_UNSIGNED_BYTE: { GLubyte x = (GLubyte)v; memcpy(p, &x, 1); break; }
    case GL_SHORT: { GLshort x = (GLshort)v; memcpy(p, &x, 2); break; }
    case GL_UNSIGNED_SHORT: { GLushort x = (GLushort)v; memcpy(p, &x, 2); break; }
    case GL_INT: { GLint x = (GLint)v; memcpy(p, &x, 4); break; }
    case GL_UNSIGNED_INT: { GLuint x = (GLuint)v; memcpy(p, &x, 4); break; }
    case GL_DOUBLE: memcpy(p, &v, 8); break;
    default: { GLfloat x = (GLfloat)v; memcpy(p, &x, 4); break; }
    }
}

/* the raw values: positions and texture coordinates small integers (exact
 * in every type), w and q 1, 2 or 4; a colour component m in 0..127 put
 * so that table 2.6 gives a byte without a rounding tie (below) */
static double pos_raw(u32 e, u32 k) { return k == 3 ? (double)(1u << (e % 3)) : (double)((e * 5 + k * 3) % 41) - 20.0; }
static double tc_raw(u32 e, u32 k) { return k == 3 ? (double)(1u << ((e + 1) % 3)) : (double)((e * 2 + k * 7) % 9) - 4.0; }
static u32 col_m(u32 e, u32 k) { return (e * 29 + k * 7 + 3) % 128; }

static double col_raw(GLenum t, u32 e, u32 k)
{
    double m = col_m(e, k);
    switch (t) {
    case GL_BYTE: return m - 64.0;
    case GL_SHORT: case GL_UNSIGNED_SHORT: return m * 257.0;
    case GL_INT: case GL_UNSIGNED_INT: return m * 16843009.0;     /* (2^32 - 1) / 255 */
    case GL_UNSIGNED_BYTE: return m;
    default: return (e % 7 == 3 && k == 1) ? 1.75 : (e % 7 == 5 && k == 0) ? -0.25 : m / 255.0;  /* and clamps */
    }
}

/* table 2.6, the clamp (2.13.9), the byte (round(255 c)) */
static u32 col_byte(GLenum t, u32 e, u32 k)
{
    double c = col_raw(t, e, k);
    switch (t) {
    case GL_BYTE: c = (2 * c + 1) / 255.0; break;
    case GL_UNSIGNED_BYTE: c = c / 255.0; break;
    case GL_SHORT: c = (2 * c + 1) / 65535.0; break;
    case GL_UNSIGNED_SHORT: c = c / 65535.0; break;
    case GL_INT: c = (2 * c + 1) / 4294967295.0; break;
    case GL_UNSIGNED_INT: c = c / 4294967295.0; break;
    }
    c = c < 0 ? 0 : c > 1 ? 1 : c;
    return (u32)(c * 255.0 + 0.5);
}

struct spec { GLint size; GLenum type; u32 pad; };   /* pad: bytes after each element (a stride) */
static u8 vb[64 * 1024], cb[64 * 1024], tb[2][64 * 1024];

static void fill(u8 *b, const struct spec *s, u32 nelem, int which /* 0 pos, 1 col, 2 tc */)
{
    u32 e, k, es = (u32)s->size * tsize(s->type), stride = es + s->pad;
    for (e = 0; e < nelem; e++)
        for (k = 0; k < (u32)s->size; k++) {
            double v = which == 0 ? pos_raw(e, k) : which == 1 ? col_raw(s->type, e, k) : tc_raw(e, k);
            put(b + e * stride + k * tsize(s->type), s->type, v);
        }
}

static GLsizei stride_of(const struct spec *s) { return s->pad ? (GLsizei)((u32)s->size * tsize(s->type) + s->pad) : 0; }

/* vertex i of the fake's last draw is element e: check its attributes */
static int vertex_ok(u32 i, u32 e, const struct spec *vs, const struct spec *cs, const struct spec *ts, int col_on,
                     int tc_on, const GLubyte *cur_col, const GLfloat *cur_tc, char *why)
{
    s32 hp = hw_of(IR_SEM_POSITION, 0), hc = hw_of(IR_SEM_COLOR, 0), ht = hw_of(IR_SEM_TEXCOORD, 0);
    const float *a;
    double w = vs->size == 4 ? pos_raw(e, 3) : 1.0;
    u32 k;
    if (hp < 0 || i >= F.draw.n) { sprintf(why, "no position input or vertex"); return 0; }
    a = F.draw.attr[i][hp];
    for (k = 0; k < 3; k++) {
        double want = k < (u32)vs->size ? pos_raw(e, k) : 0.0;     /* as given: the program takes w */
        if (fabs(a[k] - want) > 1e-5) { sprintf(why, "position %u of element %u: %f, want %f", k, e, a[k], want); return 0; }
    }
    if (a[3] != (float)w) { sprintf(why, "position w %f, want %f", a[3], w); return 0; }
    if (hc >= 0) {
        a = F.draw.attr[i][hc];
        for (k = 0; k < 4; k++) {
            u32 want = col_on ? (k < (u32)cs->size ? col_byte(cs->type, e, k) : 255) : cur_col[k];
            u32 got = (u32)(a[k] * 255.0f + 0.5f);
            if (got != want) { sprintf(why, "colour %u of element %u: %u, want %u", k, e, got, want); return 0; }
        }
    }
    if (ht >= 0) {
        /* G21: all four as given, GL's (0, 0, 0, 1) where the array has
         * none; q (an array of four) is the pixel program's to divide by */
        a = F.draw.attr[i][ht];
        for (k = 0; k < 4; k++) {
            double want = tc_on ? (k < (u32)ts->size ? tc_raw(e, k) : k == 3 ? 1.0 : 0.0) : cur_tc[k];
            if (fabs(a[k] - want) > 1e-5) { sprintf(why, "texcoord %u of element %u: %f, want %f", k, e, a[k], want); return 0; }
        }
        if (gl_scr.fp && ((const struct ffps_key *)gl_scr.fp->key)->st[0].proj != (tc_on && ts->size == 4)) {
            sprintf(why, "stage 0 projected %u, the array has %d components", ((const struct ffps_key *)gl_scr.fp->key)->st[0].proj,
                    ts->size);
            return 0;
        }
    }
    return 1;
}

static const GLenum vtypes[4] = { GL_SHORT, GL_INT, GL_FLOAT, GL_DOUBLE };
static const GLenum ctypes[8] = { GL_BYTE, GL_UNSIGNED_BYTE, GL_SHORT, GL_UNSIGNED_SHORT, GL_INT, GL_UNSIGNED_INT,
                                  GL_FLOAT, GL_DOUBLE };

/* one draw of the arrays (vs, cs, ts) in each of the four ways, every
 * vertex judged; 0 or the failures */
static u32 draws(const struct spec *vs, const struct spec *cs, const struct spec *ts, int col_on, int tc_on)
{
    static const u32 elems[9] = { 7, 3, 5, 9, 4, 8, 3, 7, 11 };
    static GLubyte i8[9];
    static GLushort i16[9];
    static GLuint i32[9];
    GLubyte cur_col[4];
    GLfloat cur_tc[4];
    u32 bad = 0, way, i;
    char why[160];
    for (i = 0; i < 9; i++) { i8[i] = (GLubyte)elems[i]; i16[i] = (GLushort)elems[i]; i32[i] = elems[i]; }
    fill(vb, vs, 16, 0);
    fill(cb, cs, 16, 1);
    fill(tb[0], ts, 16, 2);
    G(VertexPointer)(vs->size, vs->type, stride_of(vs), vb);
    G(ColorPointer)(cs->size, cs->type, stride_of(cs), cb);
    G(TexCoordPointer)(ts->size, ts->type, stride_of(ts), tb[0]);
    G(EnableClientState)(GL_VERTEX_ARRAY);
    if (col_on) G(EnableClientState)(GL_COLOR_ARRAY);
    else G(DisableClientState)(GL_COLOR_ARRAY);
    if (tc_on) G(EnableClientState)(GL_TEXTURE_COORD_ARRAY);
    else G(DisableClientState)(GL_TEXTURE_COORD_ARRAY);
    G(Color4ub)(64, 128, 192, 32);
    G(TexCoord2f)(0.25f, -3.0f);
    cur_col[0] = 64; cur_col[1] = 128; cur_col[2] = 192; cur_col[3] = 32;
    cur_tc[0] = 0.25f; cur_tc[1] = -3.0f; cur_tc[2] = 0.0f; cur_tc[3] = 1.0f;
    for (way = 0; way < 5; way++) {
        u32 n = way == 0 ? 6 : 9, before = F.draw.draws;
        switch (way) {
        case 0: G(DrawArrays)(GL_TRIANGLES, 3, 6); break;
        case 1: G(DrawElements)(GL_TRIANGLES, 9, GL_UNSIGNED_BYTE, i8); break;
        case 2: G(DrawElements)(GL_TRIANGLES, 9, GL_UNSIGNED_SHORT, i16); break;
        case 3: G(DrawElements)(GL_TRIANGLES, 9, GL_UNSIGNED_INT, i32); break;
        default: X(DrawRangeElements)(GL_TRIANGLES, 3, 11, 9, GL_UNSIGNED_SHORT, i16); break;
        }
        G(Flush)();                     /* the fake decodes what is kicked */
        if (err() != GL_NO_ERROR || F.draw.draws != before + 1 || F.draw.n != n || F.draw.prim != GL_TRIANGLES ||
            F.draw.oob || F.draw.off || F.draw.badfmt) {
            CHECKF(0, "way %u: pos %d/%x col %d/%x tc %d/%x: %u draws, %u vertices, prim %u, oob %u off %u fmt %u", way,
                   vs->size, vs->type, cs->size, cs->type, ts->size, ts->type, F.draw.draws - before, F.draw.n,
                   F.draw.prim, F.draw.oob, F.draw.off, F.draw.badfmt);
            bad++;
            continue;
        }
        for (i = 0; i < n; i++) {
            u32 e = way == 0 ? 3 + i : elems[i];
            if (!vertex_ok(i, e, vs, cs, ts, col_on, tc_on, cur_col, cur_tc, why)) {
                CHECKF(0, "way %u: pos %d/%x/%u col %d/%x/%u tc %d/%x/%u: vertex %u: %s", way, vs->size, vs->type, vs->pad,
                       cs->size, cs->type, cs->pad, ts->size, ts->type, ts->pad, i, why);
                bad++;
                break;
            }
        }
        checks++;
    }
    return bad;
}

static void formats(void)
{
    u32 v, cc, t, pad, n = 0, bad = 0;
    struct spec vs, cs, ts;
    tex_on(0, 1);
    /* each array through its sizes, types and two strides, the others at
     * the games' formats; then the colour and the texture array off */
    for (pad = 0; pad < 2; pad++) {
        for (v = 0; v < 3 * 4; v++) {
            vs.size = 2 + (GLint)(v / 4); vs.type = vtypes[v % 4]; vs.pad = pad * 8;
            cs.size = 4; cs.type = GL_UNSIGNED_BYTE; cs.pad = 0;
            ts.size = 2; ts.type = GL_FLOAT; ts.pad = 0;
            bad += draws(&vs, &cs, &ts, 1, 1);
            n++;
        }
        for (cc = 0; cc < 2 * 8; cc++) {
            vs.size = 3; vs.type = GL_FLOAT; vs.pad = 4;
            cs.size = 3 + (GLint)(cc / 8); cs.type = ctypes[cc % 8]; cs.pad = pad * 4;
            ts.size = 2; ts.type = GL_FLOAT; ts.pad = 8;
            bad += draws(&vs, &cs, &ts, 1, 1);
            n++;
        }
        for (t = 0; t < 4 * 4; t++) {
            vs.size = 3; vs.type = GL_FLOAT; vs.pad = 0;
            cs.size = 4; cs.type = GL_FLOAT; cs.pad = 0;
            ts.size = 1 + (GLint)(t / 4); ts.type = vtypes[t % 4]; ts.pad = pad * 12;
            bad += draws(&vs, &cs, &ts, 1, 1);
            n++;
        }
    }
    vs.size = 4; vs.type = GL_FLOAT; vs.pad = 0;
    cs.size = 4; cs.type = GL_UNSIGNED_BYTE; cs.pad = 0;
    ts.size = 2; ts.type = GL_FLOAT; ts.pad = 0;
    bad += draws(&vs, &cs, &ts, 0, 1);
    bad += draws(&vs, &cs, &ts, 1, 0);
    bad += draws(&vs, &cs, &ts, 0, 0);
    tex_on(0, 0);
    bad += draws(&vs, &cs, &ts, 1, 1);  /* no texture: no texture coordinates read */
    CHECK(hw_of(IR_SEM_TEXCOORD, 0) < 0);
    /* random combinations */
    srand(11);
    tex_on(0, 1);
    for (v = 0; v < 200; v++) {
        vs.size = 2 + rand() % 3; vs.type = vtypes[rand() % 4]; vs.pad = (u32)(rand() % 3) * 4;
        cs.size = 3 + rand() % 2; cs.type = ctypes[rand() % 8]; cs.pad = (u32)(rand() % 3) * 4;
        ts.size = 1 + rand() % 4; ts.type = vtypes[rand() % 4]; ts.pad = (u32)(rand() % 3) * 4;
        bad += draws(&vs, &cs, &ts, rand() & 1, rand() & 1);
        n++;
    }
    tex_on(0, 0);
    printf("test_gl_arrays: %u array combinations drawn five ways, %u failed\n", n, bad);
}

/* the raw path: a float array at the client's stride is fetched there,
 * the others converted (stride of the converted format) */
static void raw_or_converted(void)
{
    struct spec vs = { 3, GL_FLOAT, 4 }, cs = { 4, GL_UNSIGNED_BYTE, 0 }, ts = { 2, GL_FLOAT, 0 };
    s32 hp, hc;
    tex_on(0, 1);
    draws(&vs, &cs, &ts, 1, 1);
    hp = hw_of(IR_SEM_POSITION, 0);
    hc = hw_of(IR_SEM_COLOR, 0);
    CHECK(hp >= 0 && hc >= 0);
    CHECK((F.last[S3][NV50_3D_VERTEX_ARRAY_FETCH(hp) / 4] & 0xfff) == 16);     /* raw, stride 16 */
    CHECK((F.last[S3][NV50_3D_VERTEX_ARRAY_FETCH(hc) / 4] & 0xfff) == 4);
    vs.type = GL_DOUBLE;
    vs.pad = 0;
    draws(&vs, &cs, &ts, 1, 1);
    CHECK((F.last[S3][NV50_3D_VERTEX_ARRAY_FETCH(hw_of(IR_SEM_POSITION, 0)) / 4] & 0xfff) == 12);   /* converted */
    /* a misaligned float array is converted too */
    {
        static u8 mis[16 * 12 + 4];
        u32 e, k;
        for (e = 0; e < 16; e++)
            for (k = 0; k < 3; k++) put(mis + 1 + e * 12 + k * 4, GL_FLOAT, pos_raw(e, k));
        G(VertexPointer)(3, GL_FLOAT, 0, mis + 1);
        G(DrawArrays)(GL_POINTS, 2, 5);
        G(Flush)();
        CHECK(F.draw.n == 5 && !F.draw.oob);
        for (e = 0; e < 5; e++) {
            const float *a = F.draw.attr[e][hw_of(IR_SEM_POSITION, 0)];
            CHECK(a[0] == (float)pos_raw(2 + e, 0) && a[1] == (float)pos_raw(2 + e, 1) && a[2] == (float)pos_raw(2 + e, 2));
        }
    }
    tex_on(0, 0);
}

/* glInterleavedArrays (table 2.5): the arrays it sets and the vertices
 * drawn from one block; the raw arrays of one block copied once */
static void interleaved(void)
{
    static const struct { GLenum f; int st, sc, sv; GLenum tc; int pc, pv, s; } t[14] = {
        { GL_V2F, 0, 0, 2, 0, 0, 0, 8 }, { GL_V3F, 0, 0, 3, 0, 0, 0, 12 },
        { GL_C4UB_V2F, 0, 4, 2, GL_UNSIGNED_BYTE, 0, 4, 12 }, { GL_C4UB_V3F, 0, 4, 3, GL_UNSIGNED_BYTE, 0, 4, 16 },
        { GL_C3F_V3F, 0, 3, 3, GL_FLOAT, 0, 12, 24 }, { GL_N3F_V3F, 0, 0, 3, 0, 0, 12, 24 },
        { GL_C4F_N3F_V3F, 0, 4, 3, GL_FLOAT, 0, 28, 40 }, { GL_T2F_V3F, 2, 0, 3, 0, 0, 8, 20 },
        { GL_T4F_V4F, 4, 0, 4, 0, 0, 16, 32 }, { GL_T2F_C4UB_V3F, 2, 4, 3, GL_UNSIGNED_BYTE, 8, 12, 24 },
        { GL_T2F_C3F_V3F, 2, 3, 3, GL_FLOAT, 8, 20, 32 }, { GL_T2F_N3F_V3F, 2, 0, 3, 0, 0, 20, 32 },
        { GL_T2F_C4F_N3F_V3F, 2, 4, 3, GL_FLOAT, 8, 36, 48 }, { GL_T4F_C4F_N3F_V4F, 4, 4, 4, GL_FLOAT, 16, 44, 60 },
    };
    static u8 blk[16 * 64];
    u32 i, e, k;
    tex_on(0, 1);
    for (i = 0; i < 14; i++) {
        GLint v;
        GLvoid *p = NULL;
        struct spec vs, cs, ts;
        char why[160];
        int ok = 1;
        memset(blk, 0, sizeof blk);
        vs.size = t[i].sv; vs.type = GL_FLOAT; vs.pad = 0;
        cs.size = t[i].sc ? t[i].sc : 4; cs.type = t[i].sc ? t[i].tc : GL_UNSIGNED_BYTE; cs.pad = 0;
        ts.size = t[i].st ? t[i].st : 2; ts.type = GL_FLOAT; ts.pad = 0;
        for (e = 0; e < 16; e++) {
            u8 *el = blk + e * (u32)t[i].s;
            for (k = 0; k < (u32)t[i].sv; k++) put(el + t[i].pv + 4 * k, GL_FLOAT, pos_raw(e, k));
            for (k = 0; k < (u32)t[i].sc; k++) put(el + t[i].pc + tsize(t[i].tc) * k, t[i].tc, col_raw(t[i].tc, e, k));
            for (k = 0; k < (u32)t[i].st; k++) put(el + 4 * k, GL_FLOAT, tc_raw(e, k));
        }
        G(EnableClientState)(GL_EDGE_FLAG_ARRAY);
        G(InterleavedArrays)(t[i].f, 0, blk);
        CHECK(err() == GL_NO_ERROR);
        CHECK(G(IsEnabled)(GL_VERTEX_ARRAY) && G(IsEnabled)(GL_COLOR_ARRAY) == (t[i].sc != 0) &&
              G(IsEnabled)(GL_TEXTURE_COORD_ARRAY) == (t[i].st != 0) && !G(IsEnabled)(GL_EDGE_FLAG_ARRAY) &&
              !G(IsEnabled)(GL_INDEX_ARRAY));
        G(GetIntegerv)(GL_VERTEX_ARRAY_STRIDE, &v);
        CHECKF(v == t[i].s, "format %x: stride %d", t[i].f, v);
        G(GetIntegerv)(GL_VERTEX_ARRAY_SIZE, &v);
        CHECK(v == t[i].sv);
        G(GetPointerv)(GL_VERTEX_ARRAY_POINTER, &p);
        CHECK(p == blk + t[i].pv);
        if (t[i].sc) {
            G(GetPointerv)(GL_COLOR_ARRAY_POINTER, &p);
            G(GetIntegerv)(GL_COLOR_ARRAY_TYPE, &v);
            CHECK(p == blk + t[i].pc && (GLenum)v == t[i].tc);
        }
        G(DrawArrays)(GL_POINTS, 1, 12);
        G(Flush)();
        CHECK(F.draw.n == 12 && !F.draw.oob);
        G(Color4ub)(64, 128, 192, 32);
        {
            static const GLubyte cur[4] = { 64, 128, 192, 32 };
            static const GLfloat ctc[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
            G(TexCoord2f)(0.0f, 0.0f);
            G(DrawArrays)(GL_POINTS, 1, 12);
            G(Flush)();
            for (e = 0; e < 12 && ok; e++)
                if (!vertex_ok(e, 1 + e, &vs, &cs, &ts, t[i].sc != 0, t[i].st != 0, cur, ctc, why)) {
                    CHECKF(0, "format %x: vertex %u: %s", t[i].f, e, why);
                    ok = 0;
                }
        }
        /* one block: every array's address within one element of the position's */
        if (t[i].f == GL_T2F_C4UB_V3F) {
            u64 ap = (u64)F.last[S3][NV50_3D_VERTEX_ARRAY_START_HIGH(hw_of(IR_SEM_POSITION, 0)) / 4] << 32 |
                     F.last[S3][NV50_3D_VERTEX_ARRAY_START_LOW(hw_of(IR_SEM_POSITION, 0)) / 4];
            u64 ac = (u64)F.last[S3][NV50_3D_VERTEX_ARRAY_START_HIGH(hw_of(IR_SEM_COLOR, 0)) / 4] << 32 |
                     F.last[S3][NV50_3D_VERTEX_ARRAY_START_LOW(hw_of(IR_SEM_COLOR, 0)) / 4];
            u64 at = (u64)F.last[S3][NV50_3D_VERTEX_ARRAY_START_HIGH(hw_of(IR_SEM_TEXCOORD, 0)) / 4] << 32 |
                     F.last[S3][NV50_3D_VERTEX_ARRAY_START_LOW(hw_of(IR_SEM_TEXCOORD, 0)) / 4];
            CHECK(ap - at == 12 && ap - ac == 4);
        }
    }
    G(InterleavedArrays)(0x1234, 0, blk);
    CHECK(err() == GL_INVALID_ENUM);
    G(InterleavedArrays)(GL_V3F, -1, blk);
    CHECK(err() == GL_INVALID_VALUE);
    G(DisableClientState)(GL_COLOR_ARRAY);
    G(DisableClientState)(GL_TEXTURE_COORD_ARRAY);
    G(DisableClientState)(GL_NORMAL_ARRAY);
    tex_on(0, 0);
}

/* glArrayElement: inside glBegin/glEnd the vertices the immediate layout
 * gets, the current values it leaves */
static void array_element(void)
{
    struct spec vs = { 3, GL_SHORT, 2 }, cs = { 3, GL_FLOAT, 0 }, ts = { 4, GL_DOUBLE, 0 };
    static const u32 el[5] = { 4, 0, 9, 9, 2 };
    char why[160];
    GLfloat cur[4];
    u32 i;
    static const GLubyte cc[4] = { 0, 0, 0, 0 };
    static const GLfloat ct[4] = { 0, 0, 0, 1 };
    tex_on(0, 1);
    fill(vb, &vs, 16, 0);
    fill(cb, &cs, 16, 1);
    fill(tb[0], &ts, 16, 2);
    G(VertexPointer)(3, GL_SHORT, stride_of(&vs), vb);
    G(ColorPointer)(3, GL_FLOAT, 0, cb);
    G(TexCoordPointer)(4, GL_DOUBLE, 0, tb[0]);
    G(EnableClientState)(GL_VERTEX_ARRAY);
    G(EnableClientState)(GL_COLOR_ARRAY);
    G(EnableClientState)(GL_TEXTURE_COORD_ARRAY);
    G(Begin)(GL_POINTS);
    for (i = 0; i < 5; i++) G(ArrayElement)((GLint)el[i]);
    G(End)();
    G(Flush)();
    CHECK(err() == GL_NO_ERROR && F.draw.n == 5);
    for (i = 0; i < 5; i++)
        if (!vertex_ok(i, el[i], &vs, &cs, &ts, 1, 1, cc, ct, why)) {
            CHECKF(0, "glArrayElement vertex %u: %s", i, why);
            break;
        }
    /* the current colour and texture coordinates are the last element's (2.8) */
    G(GetFloatv)(GL_CURRENT_COLOR, cur);
    CHECK(fabs(cur[0] - col_byte(GL_FLOAT, 2, 0) / 255.0) < 0.003 && cur[3] == 1.0f);
    G(GetFloatv)(GL_CURRENT_TEXTURE_COORDS, cur);
    CHECK(cur[0] == (float)tc_raw(2, 0) && cur[3] == (float)tc_raw(2, 3));
    /* outside glBegin/glEnd: the current values, no vertex */
    G(ArrayElement)(5);
    G(GetFloatv)(GL_CURRENT_TEXTURE_COORDS, cur);
    CHECK(cur[0] == (float)tc_raw(5, 0) && err() == GL_NO_ERROR);
    G(DisableClientState)(GL_COLOR_ARRAY);
    G(DisableClientState)(GL_TEXTURE_COORD_ARRAY);
    tex_on(0, 0);
}

/* the state of table 6.6, errors, draws that draw nothing */
static void state_errors(void)
{
    GLint v;
    GLvoid *p;
    GLboolean b;
    u32 draws0;
    G(DisableClientState)(GL_VERTEX_ARRAY);
    CHECK(!G(IsEnabled)(GL_VERTEX_ARRAY) && !G(IsEnabled)(GL_NORMAL_ARRAY));
    G(GetBooleanv)(GL_VERTEX_ARRAY, &b);
    CHECK(b == GL_FALSE && err() == GL_NO_ERROR);
    G(VertexPointer)(1, GL_FLOAT, 0, vb);
    CHECK(err() == GL_INVALID_VALUE);
    G(VertexPointer)(3, GL_UNSIGNED_BYTE, 0, vb);
    CHECK(err() == GL_INVALID_ENUM);
    G(VertexPointer)(3, GL_FLOAT, -4, vb);
    CHECK(err() == GL_INVALID_VALUE);
    G(ColorPointer)(2, GL_FLOAT, 0, cb);
    CHECK(err() == GL_INVALID_VALUE);
    G(TexCoordPointer)(5, GL_FLOAT, 0, cb);
    CHECK(err() == GL_INVALID_VALUE);
    G(TexCoordPointer)(2, GL_BYTE, 0, cb);
    CHECK(err() == GL_INVALID_ENUM);
    G(NormalPointer)(GL_UNSIGNED_BYTE, 0, cb);
    CHECK(err() == GL_INVALID_ENUM);
    G(EnableClientState)(GL_TEXTURE_2D);
    CHECK(err() == GL_INVALID_ENUM);
    G(VertexPointer)(2, GL_SHORT, 6, vb);
    G(NormalPointer)(GL_BYTE, 0, cb);
    G(GetIntegerv)(GL_VERTEX_ARRAY_SIZE, &v); CHECK(v == 2);
    G(GetIntegerv)(GL_VERTEX_ARRAY_TYPE, &v); CHECK(v == GL_SHORT);
    G(GetIntegerv)(GL_VERTEX_ARRAY_STRIDE, &v); CHECK(v == 6);
    G(GetIntegerv)(GL_NORMAL_ARRAY_TYPE, &v); CHECK(v == GL_BYTE);
    G(GetPointerv)(GL_NORMAL_ARRAY_POINTER, &p); CHECK(p == cb);
    G(GetPointerv)(GL_TEXTURE_2D, &p); CHECK(err() == GL_INVALID_ENUM);
    /* no vertex array: nothing drawn (2.8) */
    draws0 = F.draw.draws;
    G(DrawArrays)(GL_TRIANGLES, 0, 3);
    G(Flush)();
    G(Flush)();
    CHECK(F.draw.draws == draws0 && err() == GL_NO_ERROR);
    G(EnableClientState)(GL_VERTEX_ARRAY);
    G(VertexPointer)(3, GL_FLOAT, 0, vb);
    G(DrawArrays)(GL_POLYGON + 1, 0, 3); CHECK(err() == GL_INVALID_ENUM);
    G(Flush)();
    G(DrawArrays)(GL_TRIANGLES, 0, -1); CHECK(err() == GL_INVALID_VALUE);
    G(Flush)();
    G(DrawElements)(GL_TRIANGLES, 3, GL_INT, vb); CHECK(err() == GL_INVALID_ENUM);
    G(Flush)();
    G(DrawElements)(GL_TRIANGLES, -3, GL_UNSIGNED_INT, vb); CHECK(err() == GL_INVALID_VALUE);
    G(Flush)();
    X(DrawRangeElements)(GL_TRIANGLES, 5, 4, 3, GL_UNSIGNED_INT, vb); CHECK(err() == GL_INVALID_VALUE);
    G(Begin)(GL_POINTS);
    G(DrawArrays)(GL_POINTS, 0, 1);
    G(Flush)();
    G(End)();
    G(Flush)();
    CHECK(err() == GL_INVALID_OPERATION);
    /* incomplete primitives are left out (2.6.1, as glBegin/glEnd) */
    G(DrawArrays)(GL_TRIANGLES, 0, 8);
    G(Flush)();
    CHECK(F.draw.n == 6);
    G(DrawArrays)(GL_QUADS, 0, 3);
    G(Flush)();
    G(DrawArrays)(GL_TRIANGLES, 0, 0);
    G(Flush)();
    CHECK(F.draw.n == 6 && err() == GL_NO_ERROR);
    /* the inline indices are the elements less the range's first */
    {
        static const GLushort idx[5] = { 12, 10, 15, 11, 13 };
        fake_log_reset(&F);
        G(DrawElements)(GL_LINE_STRIP, 5, GL_UNSIGNED_SHORT, idx);
        G(Flush)();
        G(Flush)();
        CHECK(fake_count(&F, S3, NV50_3D_VB_ELEMENT_U32) == 1 && fake_nth(&F, S3, NV50_3D_VB_ELEMENT_U32, 0) == 2);
        CHECK(fake_count(&F, S3, NV50_3D_VB_ELEMENT_U16) == 2 && fake_nth(&F, S3, NV50_3D_VB_ELEMENT_U16, 0) == (0u | 5u << 16) &&
              fake_nth(&F, S3, NV50_3D_VB_ELEMENT_U16, 1) == (1u | 3u << 16));
    }
}

/* GL_EXT_compiled_vertex_array */
static u64 start_of(s32 hw)
{
    return (u64)F.last[S3][NV50_3D_VERTEX_ARRAY_START_HIGH(hw) / 4] << 32 | F.last[S3][NV50_3D_VERTEX_ARRAY_START_LOW(hw) / 4];
}

static void locked(void)
{
    struct spec vs = { 3, GL_FLOAT, 4 }, cs = { 4, GL_UNSIGNED_BYTE, 0 }, ts = { 2, GL_FLOAT, 0 };
    static const GLuint idx[6] = { 2, 0, 1, 2, 3, 0 }, idx2[3] = { 1, 9, 2 };
    static const GLubyte cc[4] = { 0, 0, 0, 0 };
    static const GLfloat ct[4] = { 0, 0, 0, 1 };
    char why[160];
    u64 pos0, col0;
    u32 ring0, i, k;
    GLint v;
    tex_on(0, 1);
    fill(vb, &vs, 16, 0);
    fill(cb, &cs, 16, 1);
    fill(tb[0], &ts, 16, 2);
    G(VertexPointer)(3, GL_FLOAT, 16, vb);
    G(ColorPointer)(4, GL_UNSIGNED_BYTE, 0, cb);
    G(TexCoordPointer)(2, GL_FLOAT, 0, tb[0]);
    G(EnableClientState)(GL_VERTEX_ARRAY);
    G(DisableClientState)(GL_COLOR_ARRAY);
    G(DisableClientState)(GL_TEXTURE_COORD_ARRAY);
    /* errors */
    X(LockArraysEXT)(-1, 4); CHECK(err() == GL_INVALID_VALUE);
    X(LockArraysEXT)(0, 0); CHECK(err() == GL_INVALID_VALUE);
    X(UnlockArraysEXT)(); CHECK(err() == GL_INVALID_OPERATION);
    /* Quake III's way: the positions locked, colours and coordinates enabled after */
    X(LockArraysEXT)(0, 4);
    CHECK(err() == GL_NO_ERROR);
    X(LockArraysEXT)(0, 4); CHECK(err() == GL_INVALID_OPERATION);
    G(GetIntegerv)(GL_ARRAY_ELEMENT_LOCK_FIRST_EXT, &v); CHECK(v == 0);
    G(GetIntegerv)(GL_ARRAY_ELEMENT_LOCK_COUNT_EXT, &v); CHECK(v == 4);
    G(EnableClientState)(GL_COLOR_ARRAY);
    G(EnableClientState)(GL_TEXTURE_COORD_ARRAY);
    G(DrawElements)(GL_TRIANGLES, 6, GL_UNSIGNED_INT, idx);
    G(Flush)();
    pos0 = start_of(hw_of(IR_SEM_POSITION, 0));
    col0 = start_of(hw_of(IR_SEM_COLOR, 0));
    for (i = 0; i < 6; i++)
        if (!vertex_ok(i, idx[i], &vs, &cs, &ts, 1, 1, cc, ct, why)) { CHECKF(0, "locked draw 1 vertex %u: %s", i, why); break; }
    /* the second pass: new colours in the same array, the positions reused */
    for (i = 0; i < 16 * 4; i++) cb[i] = (u8)(255 - cb[i]);
    ring0 = gl_scr.ring_next;
    G(DrawElements)(GL_TRIANGLES, 6, GL_UNSIGNED_INT, idx);
    G(Flush)();
    CHECK(start_of(hw_of(IR_SEM_POSITION, 0)) == pos0);          /* the locked copy */
    CHECK(start_of(hw_of(IR_SEM_COLOR, 0)) != col0);             /* copied again: not locked */
    CHECK(gl_scr.ring_next > ring0);
    for (i = 0; i < 6; i++) {
        const float *a = F.draw.attr[i][hw_of(IR_SEM_COLOR, 0)];
        if ((u32)(a[0] * 255.0f + 0.5f) != (u32)(255 - col_byte(GL_UNSIGNED_BYTE, idx[i], 0))) {
            CHECKF(0, "locked draw 2 vertex %u: colour %f", i, a[0]);
            break;
        }
    }
    for (i = 0; i < 16 * 4; i++) cb[i] = (u8)(255 - cb[i]);     /* the colours as filled again */
    /* positions changed under the lock may be ignored (the extension allows it): they are */
    for (k = 0; k < 4; k++) ((float *)vb)[k * 4] = 1000.0f;
    G(DrawElements)(GL_TRIANGLES, 6, GL_UNSIGNED_INT, idx);
    G(Flush)();
    CHECK(F.draw.attr[0][hw_of(IR_SEM_POSITION, 0)][0] == (float)pos_raw(2, 0));
    /* an index outside the locked range: drawn as unlocked, from the arrays as they are */
    G(DrawElements)(GL_TRIANGLES, 3, GL_UNSIGNED_INT, idx2);
    G(Flush)();
    CHECK(F.draw.n == 3 && F.draw.attr[0][hw_of(IR_SEM_POSITION, 0)][0] == 1000.0f &&
          F.draw.attr[1][hw_of(IR_SEM_POSITION, 0)][0] == (float)pos_raw(9, 0));
    /* a locked array's pointer changed: copied anew */
    fill(vb, &vs, 16, 0);
    G(VertexPointer)(3, GL_FLOAT, 0, tb[1]);
    {
        struct spec v2 = { 3, GL_FLOAT, 0 };
        fill(tb[1], &v2, 16, 0);
        G(DrawElements)(GL_TRIANGLES, 6, GL_UNSIGNED_INT, idx);
        G(Flush)();
        CHECK(start_of(hw_of(IR_SEM_POSITION, 0)) != pos0);
        for (i = 0; i < 6; i++)
            if (!vertex_ok(i, idx[i], &v2, &cs, &ts, 1, 1, cc, ct, why)) { CHECKF(0, "repointed vertex %u: %s", i, why); break; }
        pos0 = start_of(hw_of(IR_SEM_POSITION, 0));
        /* the ring goes round: the copy is made again (it would be stale) */
        {
            u32 r, q;
            G(DisableClientState)(GL_COLOR_ARRAY);
            for (r = 0; r < 20; r++) {
                G(Begin)(GL_POINTS);
                for (q = 0; q < 30000; q++) G(Vertex2f)((GLfloat)q, (GLfloat)r);
                G(End)();
                G(Flush)();
            }
            G(EnableClientState)(GL_COLOR_ARRAY);
            G(DrawElements)(GL_TRIANGLES, 6, GL_UNSIGNED_INT, idx);
            G(Flush)();
            for (i = 0; i < 6; i++)
                if (!vertex_ok(i, idx[i], &v2, &cs, &ts, 1, 1, cc, ct, why)) { CHECKF(0, "after the ring went round, vertex %u: %s", i, why); break; }
        }
    }
    X(UnlockArraysEXT)();
    CHECK(err() == GL_NO_ERROR);
    G(GetIntegerv)(GL_ARRAY_ELEMENT_LOCK_COUNT_EXT, &v); CHECK(v == 0);
    /* arrays enabled at the lock are all locked: nothing copied by the second draw */
    G(VertexPointer)(3, GL_FLOAT, 16, vb);
    X(LockArraysEXT)(0, 4);
    G(DrawArrays)(GL_TRIANGLE_STRIP, 0, 4);
    G(Flush)();
    ring0 = gl_scr.ring_next;
    pos0 = start_of(hw_of(IR_SEM_POSITION, 0));
    col0 = start_of(hw_of(IR_SEM_COLOR, 0));
    G(DrawArrays)(GL_TRIANGLE_STRIP, 0, 4);
    G(Flush)();
    CHECK(gl_scr.ring_next == ring0 && start_of(hw_of(IR_SEM_POSITION, 0)) == pos0 &&
          start_of(hw_of(IR_SEM_COLOR, 0)) == col0);
    for (i = 0; i < 4; i++)
        if (!vertex_ok(i, i, &vs, &cs, &ts, 1, 1, cc, ct, why)) { CHECKF(0, "all locked vertex %u: %s", i, why); break; }
    /* a locked array rewritten and specified again at the same address (the
     * Quake III engine's fog pass, tr_shade.c RB_FogPass): copied anew, the
     * positions' copy kept */
    for (i = 0; i < 16 * 4; i++) cb[i] = (u8)(255 - cb[i]);
    G(EnableClientState)(GL_COLOR_ARRAY);
    G(ColorPointer)(4, GL_UNSIGNED_BYTE, 0, cb);
    G(DrawArrays)(GL_TRIANGLE_STRIP, 0, 4);
    G(Flush)();
    CHECK(start_of(hw_of(IR_SEM_POSITION, 0)) == pos0 && start_of(hw_of(IR_SEM_COLOR, 0)) != col0);
    for (i = 0; i < 4; i++) {
        const float *a = F.draw.attr[i][hw_of(IR_SEM_COLOR, 0)];
        if ((u32)(a[0] * 255.0f + 0.5f) != (u32)(255 - col_byte(GL_UNSIGNED_BYTE, i, 0))) {
            CHECKF(0, "respecified locked colours, vertex %u: colour %f", i, a[0]);
            break;
        }
    }
    /* ... and reused again by the draw after it */
    col0 = start_of(hw_of(IR_SEM_COLOR, 0));
    ring0 = gl_scr.ring_next;
    G(DrawArrays)(GL_TRIANGLE_STRIP, 0, 4);
    G(Flush)();
    CHECK(gl_scr.ring_next == ring0 && start_of(hw_of(IR_SEM_COLOR, 0)) == col0);
    for (i = 0; i < 16 * 4; i++) cb[i] = (u8)(255 - cb[i]);
    X(UnlockArraysEXT)();
    G(DisableClientState)(GL_COLOR_ARRAY);
    G(DisableClientState)(GL_TEXTURE_COORD_ARRAY);
    tex_on(0, 0);
}

/* draws whose copies are larger than the ring gives one draw: in pieces
 * that draw the same */
/* gl_draw_done: a batch goes to the GPU after the draw that brings it to
 * GL_KICK_WORDS of commands, not only at glFlush, glFinish or the swap; a
 * small draw stays in the batch */
static void kicked(void)
{
    static const float v[9] = { 0, 0, 0, 1, 0, 0, 0, 1, 0 };
    static GLushort idx[3000];
    u32 i, k0, d0;
    for (i = 0; i < 3000; i++) idx[i] = (GLushort)(i % 3);
    G(VertexPointer)(3, GL_FLOAT, 0, v);
    G(EnableClientState)(GL_VERTEX_ARRAY);
    G(Flush)();
    k0 = F.kicks;
    d0 = F.draw.draws;
    G(DrawElements)(GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, idx);
    CHECK(F.kicks == k0);
    /* 3000 short indices are 1500 words: the third draw passes 4096 */
    for (i = 0; i < 8; i++) G(DrawElements)(GL_TRIANGLES, 3000, GL_UNSIGNED_SHORT, idx);
    CHECK(GL_KICK_WORDS == 4096 && F.kicks - k0 == 2);
    G(Flush)();
    CHECK(F.kicks - k0 == 3 && F.draw.draws - d0 == 9 && err() == GL_NO_ERROR);
    G(Flush)();
}

/* GP1: a copy is not read back; what makes it complete is the kick. Six
 * draws in one batch, the client's arrays rewritten after each: when the
 * batch is handed over (and the fake carries out each draw's fetch from
 * the ring), every draw finds the vertices its own call copied, and an
 * immediate draw in the same batch its own */
static float snap_x[8][3];
static u32 snap_col[8][3], nsnap;
static s32 snap_pos, snap_cola;

static void snap_draw(struct fake *f)
{
    u32 i;
    if (nsnap >= 8 || f->draw.n != 3) return;
    for (i = 0; i < 3; i++) {
        snap_x[nsnap][i] = f->draw.attr[i][snap_pos][0];
        snap_col[nsnap][i] = snap_cola >= 0 ? (u32)(f->draw.attr[i][snap_cola][1] * 255.0f + 0.5f) : 0;
    }
    nsnap++;
}

static void copied_at_kick(void)
{
    static float v[3][3];
    static GLubyte col[3][4];
    u32 k0, d, i;
    G(VertexPointer)(3, GL_FLOAT, 0, v);
    G(ColorPointer)(4, GL_UNSIGNED_BYTE, 0, col);
    G(EnableClientState)(GL_VERTEX_ARRAY);
    G(EnableClientState)(GL_COLOR_ARRAY);
    G(DrawArrays)(GL_TRIANGLES, 0, 3);  /* the programs bound before the hook looks */
    G(Flush)();
    snap_pos = hw_of(IR_SEM_POSITION, 0);
    snap_cola = hw_of(IR_SEM_COLOR, 0);
    nsnap = 0;
    F.on_draw = snap_draw;
    k0 = F.kicks;
    for (d = 0; d < 6; d++) {
        for (i = 0; i < 3; i++) {
            v[i][0] = (float)(d * 100 + i);
            v[i][1] = (float)i;
            v[i][2] = 0.0f;
            col[i][0] = 0;
            col[i][1] = (GLubyte)(d * 40 + i);
            col[i][2] = 0;
            col[i][3] = 255;
        }
        if (d == 3) {                   /* an immediate draw between them */
            G(Begin)(GL_TRIANGLES);
            for (i = 0; i < 3; i++) {
                G(Color4ub)(0, (GLubyte)(d * 40 + i), 0, 255);
                G(Vertex3f)((float)(d * 100 + i), (float)i, 0.0f);
            }
            G(End)();
        } else {
            G(DrawArrays)(GL_TRIANGLES, 0, 3);
        }
    }
    CHECK(F.kicks == k0 && nsnap == 0);  /* nothing handed over yet */
    for (i = 0; i < 3; i++) v[i][0] = col[i][1] = 0;   /* and the arrays changed once more */
    G(Flush)();
    F.on_draw = NULL;
    CHECK(F.kicks == k0 + 1 && nsnap == 6);
    for (d = 0; d < nsnap; d++)
        for (i = 0; i < 3; i++)
            if (snap_x[d][i] != (float)(d * 100 + i) || snap_col[d][i] != d * 40 + i) {
                CHECKF(0, "draw %u vertex %u: x %f colour %u", d, i, snap_x[d][i], snap_col[d][i]);
                d = nsnap;
                break;
            }
    G(DisableClientState)(GL_COLOR_ARRAY);
    CHECK(err() == GL_NO_ERROR);
}

static void big(void)
{
    static float big_v[400000 * 3];
    u32 i, draws0, lines0;
    for (i = 0; i < 400000; i++) {
        big_v[i * 3] = (float)i;
        big_v[i * 3 + 1] = (float)(i % 7);
        big_v[i * 3 + 2] = 0.0f;
    }
    G(VertexPointer)(3, GL_FLOAT, 0, big_v);
    G(EnableClientState)(GL_VERTEX_ARRAY);
    draws0 = F.draw.draws;
    lines0 = F.lines;
    G(DrawArrays)(GL_TRIANGLE_STRIP, 0, 400000);
    G(Flush)();
    G(Flush)();
    CHECK(F.draw.draws - draws0 >= 4 && (C->logged & GL_LOG_ARRBIG) && F.lines >= lines0 + 1);   /* pieces; logged */
    /* the last piece ends with the last vertex and starts an even number in */
    CHECK(F.draw.prim == GL_TRIANGLE_STRIP && F.draw.attr[F.draw.n - 1][hw_of(IR_SEM_POSITION, 0)][0] == 399999.0f);
    CHECK(((u32)F.draw.attr[0][hw_of(IR_SEM_POSITION, 0)][0] & 1) == 0);
    draws0 = F.draw.draws;
    G(DrawArrays)(GL_TRIANGLE_FAN, 0, 400000);
    G(Flush)();
    G(Flush)();
    CHECK(F.draw.draws - draws0 >= 4 && F.draw.attr[0][hw_of(IR_SEM_POSITION, 0)][0] == 0.0f);   /* the first vertex again */
    CHECK(err() == GL_NO_ERROR);
}

/* GL 1.4's multiple draws (2.8; docs/history/plans/gl14-plan.md WP1): one draw a
 * range whose count is above 0, in order, each as glDrawArrays' or
 * glDrawElements' own; a count of 0 or below and a NULL index list skipped
 * without an error (1.4's loop); a negative first that range's
 * GL_INVALID_VALUE; a negative primcount GL_INVALID_VALUE and a bad mode or
 * type GL_INVALID_ENUM with nothing drawn; inside glBegin/glEnd
 * GL_INVALID_OPERATION; locked arrays reused */
static u32 md_n, md_cnt[8], md_prim[8];
static float md_x0[8];
static s32 md_pos;

static void md_draw(struct fake *f)
{
    if (md_n < 8) {
        md_cnt[md_n] = f->draw.n;
        md_prim[md_n] = f->draw.prim;
        md_x0[md_n] = f->draw.n ? f->draw.attr[0][md_pos][0] : -1.0f;
    }
    md_n++;
}

static void multidraw(void)
{
    static float v[16][2];
    static const GLint first[4] = { 0, 4, 8, 12 }, bad_first[2] = { -1, 4 };
    static const GLsizei count[4] = { 4, 0, -2, 3 }, two[2] = { 3, 3 };
    static const GLubyte ub[3] = { 9, 10, 11 };
    static const GLushort us[3] = { 5, 6, 7 };
    static const GLuint ui[3] = { 13, 14, 15 };
    static const GLsizei ecount[3] = { 3, 3, 0 };
    const GLvoid *pi[3];
    GLenum types[3] = { GL_UNSIGNED_BYTE, GL_UNSIGNED_SHORT, GL_UNSIGNED_INT };
    u32 i, t, reuse;
    for (i = 0; i < 16; i++) {
        v[i][0] = (float)i;
        v[i][1] = (float)(i * 2);
    }
    G(DisableClientState)(GL_COLOR_ARRAY);
    G(DisableClientState)(GL_TEXTURE_COORD_ARRAY);
    G(VertexPointer)(2, GL_FLOAT, 0, v);
    G(EnableClientState)(GL_VERTEX_ARRAY);
    G(DrawArrays)(GL_POINTS, 0, 1);
    G(Flush)();
    md_pos = hw_of(IR_SEM_POSITION, 0);
    CHECK(md_pos >= 0);
    F.on_draw = md_draw;
    md_n = 0;
    X(MultiDrawArrays)(GL_TRIANGLE_STRIP, first, count, 4);
    G(Flush)();
    CHECK(err() == GL_NO_ERROR && md_n == 2 && md_cnt[0] == 4 && md_x0[0] == 0.0f && md_cnt[1] == 3 &&
          md_x0[1] == 12.0f && md_prim[0] == GL_TRIANGLE_STRIP && md_prim[1] == GL_TRIANGLE_STRIP);
    md_n = 0;
    X(MultiDrawArraysEXT)(GL_LINES, bad_first, two, 2);
    G(Flush)();
    CHECK(err() == GL_INVALID_VALUE && md_n == 1 && md_cnt[0] == 2 && md_x0[0] == 4.0f);   /* GL_LINES: whole lines */
    md_n = 0;
    X(MultiDrawArrays)(GL_TRIANGLE_STRIP, first, count, 0);
    X(MultiDrawArrays)(GL_TRIANGLE_STRIP, NULL, NULL, 3);
    G(Flush)();
    CHECK(err() == GL_NO_ERROR && md_n == 0);
    X(MultiDrawArrays)(GL_TRIANGLE_STRIP, first, count, -1);
    CHECK(err() == GL_INVALID_VALUE);
    X(MultiDrawArrays)(0x1234, first, count, 4);
    CHECK(err() == GL_INVALID_ENUM);
    for (t = 0; t < 3; t++) {
        pi[0] = t == 0 ? (const GLvoid *)ub : t == 1 ? (const GLvoid *)us : (const GLvoid *)ui;
        pi[1] = NULL;
        pi[2] = pi[0];
        md_n = 0;
        X(MultiDrawElements)(GL_TRIANGLES, ecount, types[t], pi, 3);
        G(Flush)();
        CHECKF(err() == GL_NO_ERROR && md_n == 1 && md_cnt[0] == 3 && md_x0[0] == (t == 0 ? 9.0f : t == 1 ? 5.0f : 13.0f),
               "type 0x%x: %u draws", types[t], md_n);
    }
    pi[0] = ub;
    pi[1] = us;
    md_n = 0;
    X(MultiDrawElementsEXT)(GL_TRIANGLES, ecount, GL_FLOAT, pi, 2);
    CHECK(err() == GL_INVALID_ENUM);
    X(MultiDrawElements)(GL_TRIANGLES, ecount, GL_UNSIGNED_BYTE, pi, -1);
    CHECK(err() == GL_INVALID_VALUE);
    X(MultiDrawElements)(GL_POLYGON + 1, ecount, GL_UNSIGNED_BYTE, pi, 1);
    CHECK(err() == GL_INVALID_ENUM);
    G(Begin)(GL_POINTS);
    X(MultiDrawArrays)(GL_POINTS, first, count, 1);
    X(MultiDrawElements)(GL_POINTS, ecount, GL_UNSIGNED_BYTE, pi, 1);
    G(End)();
    G(Flush)();
    CHECK(err() == GL_INVALID_OPERATION && md_n == 0);
    /* locked: the ranges inside the lock draw from its copy (made once) */
    X(LockArraysEXT)(0, 16);
    reuse = C->stat.lock_reuse;
    md_n = 0;
    X(MultiDrawArrays)(GL_TRIANGLE_STRIP, first, count, 4);
    G(Flush)();
    CHECK(err() == GL_NO_ERROR && md_n == 2 && md_x0[1] == 12.0f && C->stat.lock_reuse == reuse + 1);
    X(UnlockArraysEXT)();
    F.on_draw = NULL;
    G(DisableClientState)(GL_VERTEX_ARRAY);
}

/* ------------------------------------------------------------ GL 1.4: the secondary colour and fog coordinate */

#define FMT_OF(a) ((a) & (NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT__MASK | NV50_3D_VERTEX_ARRAY_ATTRIB_TYPE__MASK))
#define FMT_UB3 (NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_8_8_8 | NV50_3D_VERTEX_ARRAY_ATTRIB_TYPE_UNORM)
#define FMT_UB4 (NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_8_8_8_8 | NV50_3D_VERTEX_ARRAY_ATTRIB_TYPE_UNORM)
#define FMT_F1  (NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_32 | NV50_3D_VERTEX_ARRAY_ATTRIB_TYPE_FLOAT)

/* element e's fog coordinate: exact in floats, negative ones among them */
static double fog_raw(u32 e) { return (double)((e * 13 + 5) % 37) * 0.5 - 7.0; }

static u8 sb[64 * 1024], fb[64 * 1024];

/* the colour sum without lighting and fog from the fog coordinate: the
 * vertex program reads COLOR1 and FOG0 (ffmap.c) */
static void sum_fog_on(int on)
{
    if (on) {
        G(Enable)(GL_COLOR_SUM);
        G(Fogi)(GL_FOG_COORDINATE_SOURCE, GL_FOG_COORDINATE);
        G(Enable)(GL_FOG);
    } else {
        G(Disable)(GL_COLOR_SUM);
        G(Fogi)(GL_FOG_COORDINATE_SOURCE, GL_FRAGMENT_DEPTH);
        G(Disable)(GL_FOG);
    }
}

/* one draw of positions (3 floats) with the secondary colour array cs (at
 * offset `soff` into sb, its stride the spec's) and the fog coordinate
 * array fs (at `foff` into fb) or the current values, through glDrawArrays
 * and glDrawElements: each vertex's COLOR1 and FOG0 as GL says, and the
 * formats the fetch used; 0 or the failures */
static u32 sf_draws(const struct spec *cs, u32 soff, int s_on, const struct spec *fs, u32 foff, int f_on, u32 want_sfmt,
                    u32 want_sstride, u32 want_ffmt, u32 want_fstride)
{
    static const GLushort ix[6] = { 9, 2, 5, 11, 0, 7 };
    struct spec vs = { 3, GL_FLOAT, 0 };
    u32 bad = 0, way, i, e, k, sstride = (u32)cs->size * tsize(cs->type) + cs->pad, ncomp = (u32)cs->size,
        fstride = tsize(fs->type) + fs->pad;
    s32 hs, hf;
    fill(vb, &vs, 16, 0);
    for (e = 0; e < 16; e++) {
        for (k = 0; k < ncomp; k++)
            put(sb + soff + e * sstride + k * tsize(cs->type), cs->type, col_raw(cs->type, e, k));
        put(fb + foff + e * fstride, fs->type, fog_raw(e));
    }
    G(VertexPointer)(3, GL_FLOAT, 0, vb);
    X(SecondaryColorPointer)(cs->size, cs->type, stride_of(cs), sb + soff);
    X(FogCoordPointer)(fs->type, fs->pad ? (GLsizei)fstride : 0, fb + foff);
    G(EnableClientState)(GL_VERTEX_ARRAY);
    if (s_on) G(EnableClientState)(GL_SECONDARY_COLOR_ARRAY);
    else G(DisableClientState)(GL_SECONDARY_COLOR_ARRAY);
    if (f_on) G(EnableClientState)(GL_FOG_COORDINATE_ARRAY);
    else G(DisableClientState)(GL_FOG_COORDINATE_ARRAY);
    X(SecondaryColor3ub)(10, 200, 77);
    X(FogCoordf)(-4.25f);
    for (way = 0; way < 2; way++) {
        u32 n = 6, before = F.draw.draws;
        if (way == 0) G(DrawArrays)(GL_TRIANGLES, 4, 6);
        else G(DrawElements)(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, ix);
        G(Flush)();
        hs = hw_of(IR_SEM_COLOR, 1);
        hf = hw_of(IR_SEM_FOG, 0);
        if (err() != GL_NO_ERROR || F.draw.draws != before + 1 || F.draw.n != n || F.draw.oob || F.draw.off ||
            F.draw.badfmt || hs < 0 || hf < 0) {
            CHECKF(0, "way %u: scolor %x/%u, fog %x/%u: %u draws, %u vertices, oob %u off %u fmt %u, inputs %d %d", way,
                   cs->type, cs->pad, fs->type, fs->pad, F.draw.draws - before, F.draw.n, F.draw.oob, F.draw.off,
                   F.draw.badfmt, hs, hf);
            bad++;
            continue;
        }
        for (i = 0; i < n; i++) {
            const float *a = F.draw.attr[i][hs], *f = F.draw.attr[i][hf];
            u32 el = way == 0 ? 4 + i : ix[i];
            for (k = 0; k < 3; k++) {
                u32 want = s_on ? col_byte(cs->type, el, k) : k == 0 ? 10 : k == 1 ? 200 : 77;
                u32 got = (u32)(a[k] * 255.0f + 0.5f);
                if (got != want) {
                    CHECKF(0, "way %u: scolor %x/%u element %u component %u: %u, want %u", way, cs->type, cs->pad, el, k,
                           got, want);
                    bad++;
                    break;
                }
            }
            if (f[0] != (float)(f_on ? fog_raw(el) : -4.25)) {
                CHECKF(0, "way %u: fog %x/%u element %u: %f, want %f", way, fs->type, fs->pad, el, f[0],
                       f_on ? fog_raw(el) : -4.25);
                bad++;
            }
        }
        /* how they were fetched (H7): as given at the client's stride, or converted */
        if (s_on) {
            u32 at = F.last[S3][NV50_3D_VERTEX_ARRAY_ATTRIB(hs) / 4], fe = F.last[S3][NV50_3D_VERTEX_ARRAY_FETCH(hs) / 4];
            CHECKF(FMT_OF(at) == want_sfmt && (fe & 0xfff) == want_sstride, "scolor %x/%u: format %x stride %u",
                   cs->type, cs->pad, FMT_OF(at), fe & 0xfff);
        } else {
            CHECK(F.last[S3][NV50_3D_VERTEX_ARRAY_ATTRIB(hs) / 4] & NV50_3D_VERTEX_ARRAY_ATTRIB_CONST);
        }
        if (f_on) {
            u32 at = F.last[S3][NV50_3D_VERTEX_ARRAY_ATTRIB(hf) / 4], fe = F.last[S3][NV50_3D_VERTEX_ARRAY_FETCH(hf) / 4];
            CHECKF(FMT_OF(at) == want_ffmt && (fe & 0xfff) == want_fstride, "fog %x/%u: format %x stride %u", fs->type,
                   fs->pad, FMT_OF(at), fe & 0xfff);
        } else {
            CHECK(F.last[S3][NV50_3D_VERTEX_ARRAY_ATTRIB(hf) / 4] & NV50_3D_VERTEX_ARRAY_ATTRIB_CONST);
        }
        checks++;
    }
    return bad;
}

static void scolor_fog(void)
{
    u32 t, pad, bad = 0, n = 0;
    struct spec cs, fs = { 1, GL_FLOAT, 0 };
    GLint v[4];
    GLvoid *ptr;
    /* the arrays are no input of a program that does not read them */
    G(Disable)(GL_LIGHTING);
    sum_fog_on(0);
    {
        struct spec vs = { 3, GL_FLOAT, 0 }, c4 = { 4, GL_UNSIGNED_BYTE, 0 }, ts = { 2, GL_FLOAT, 0 };
        draws(&vs, &c4, &ts, 1, 0);
        CHECK(hw_of(IR_SEM_COLOR, 1) < 0 && hw_of(IR_SEM_FOG, 0) < 0);
    }
    sum_fog_on(1);
    /* each type of the secondary colour packed and padded, a float fog
     * coordinate packed: unsigned bytes 4-byte aligned at a 4-byte stride
     * as they are (8_8_8), packed ones (a stride of 3) converted */
    for (pad = 0; pad < 2; pad++)
        for (t = 0; t < 8; t++) {
            u32 es = 3 * tsize(ctypes[t]);
            int raw = ctypes[t] == GL_UNSIGNED_BYTE && pad;
            cs.size = 3; cs.type = ctypes[t]; cs.pad = pad ? (4 - es % 4) % 4 + 4 : 0;
            bad += sf_draws(&cs, 0, 1, &fs, 0, 1, raw ? FMT_UB3 : FMT_UB4, raw ? es + cs.pad : 4, FMT_F1, 4);
            n++;
        }
    /* the games' shapes (tmp/gl14/wp0's reading): Unreal Tournament's
     * colour and secondary colour interleaved in 8-byte records (the
     * secondary at 4), Deus Ex's at a stride of 36; the fog coordinate in
     * doubles (converted), floats padded (as they are), floats at an odd
     * address (converted) */
    cs.size = 3; cs.type = GL_UNSIGNED_BYTE; cs.pad = 5;
    bad += sf_draws(&cs, 4, 1, &fs, 0, 1, FMT_UB3, 8, FMT_F1, 4);
    cs.pad = 33;
    fs.type = GL_DOUBLE; fs.pad = 0;
    bad += sf_draws(&cs, 0, 1, &fs, 0, 1, FMT_UB3, 36, FMT_F1, 4);
    fs.type = GL_FLOAT; fs.pad = 8;
    bad += sf_draws(&cs, 0, 1, &fs, 0, 1, FMT_UB3, 36, FMT_F1, 12);
    fs.pad = 0;
    bad += sf_draws(&cs, 1, 1, &fs, 1, 1, FMT_UB4, 4, FMT_F1, 4);  /* both at odd addresses: converted */
    fs.type = GL_DOUBLE; fs.pad = 8;
    bad += sf_draws(&cs, 0, 1, &fs, 0, 1, FMT_UB3, 36, FMT_F1, 4);
    /* 8_8_8 at a stride of 4 (one byte between the elements); four
     * components (taken beyond table 2.4: Mesa's and the later versions'
     * rule), unsigned bytes as 8_8_8_8, the other types converted */
    cs.size = 3; cs.type = GL_UNSIGNED_BYTE; cs.pad = 1;
    fs.type = GL_FLOAT; fs.pad = 0;
    bad += sf_draws(&cs, 0, 1, &fs, 0, 1, FMT_UB3, 4, FMT_F1, 4);
    bad += sf_draws(&cs, 8, 1, &fs, 0, 1, FMT_UB3, 4, FMT_F1, 4);
    cs.size = 4; cs.pad = 0;
    bad += sf_draws(&cs, 0, 1, &fs, 0, 1, FMT_UB4, 4, FMT_F1, 4);
    cs.pad = 4;
    bad += sf_draws(&cs, 4, 1, &fs, 0, 1, FMT_UB4, 8, FMT_F1, 4);
    cs.type = GL_FLOAT; cs.pad = 0;
    bad += sf_draws(&cs, 0, 1, &fs, 0, 1, FMT_UB4, 4, FMT_F1, 4);
    cs.type = GL_SHORT;
    bad += sf_draws(&cs, 0, 1, &fs, 0, 1, FMT_UB4, 4, FMT_F1, 4);
    n += 6;
    cs.size = 3; cs.type = GL_UNSIGNED_BYTE; cs.pad = 33;
    /* the arrays off: the current values as constants */
    fs.type = GL_FLOAT; fs.pad = 0;
    bad += sf_draws(&cs, 0, 0, &fs, 0, 1, 0, 0, FMT_F1, 4);
    bad += sf_draws(&cs, 0, 1, &fs, 0, 0, FMT_UB3, 36, 0, 0);
    bad += sf_draws(&cs, 0, 0, &fs, 0, 0, 0, 0, 0, 0);
    n += 8;
    printf("test_gl_arrays: GL 1.4: %u secondary colour and fog coordinate array combinations drawn two ways, %u failed\n",
           n, bad);
    /* glArrayElement: the current values (2.8), the secondary colour by table 2.6 */
    cs.type = GL_SHORT; cs.pad = 0;
    fs.type = GL_DOUBLE; fs.pad = 0;
    sf_draws(&cs, 0, 1, &fs, 0, 1, FMT_UB4, 4, FMT_F1, 4);
    G(Begin)(GL_POINTS);
    G(ArrayElement)(5);
    G(End)();
    G(Flush)();
    {
        GLfloat c[4], fc = 0;
        G(GetFloatv)(GL_CURRENT_SECONDARY_COLOR, c);
        G(GetFloatv)(GL_CURRENT_FOG_COORDINATE, &fc);
        CHECK(err() == GL_NO_ERROR && fabs(c[0] - (2 * col_raw(GL_SHORT, 5, 0) + 1) / 65535.0) < 1e-6 &&
              fabs(c[2] - (2 * col_raw(GL_SHORT, 5, 2) + 1) / 65535.0) < 1e-6 && c[3] == 1.0f &&
              fc == (float)fog_raw(5));
    }
    /* the state of table 6.6 */
    G(GetIntegerv)(GL_SECONDARY_COLOR_ARRAY_SIZE, v);
    G(GetIntegerv)(GL_SECONDARY_COLOR_ARRAY_TYPE, v + 1);
    G(GetIntegerv)(GL_FOG_COORDINATE_ARRAY_TYPE, v + 2);
    G(GetIntegerv)(GL_FOG_COORDINATE_ARRAY_STRIDE, v + 3);
    CHECK(err() == GL_NO_ERROR && v[0] == 3 && v[1] == GL_SHORT && v[2] == GL_DOUBLE && v[3] == 0);
    G(GetPointerv)(GL_SECONDARY_COLOR_ARRAY_POINTER, &ptr);
    CHECK(ptr == (GLvoid *)sb);
    G(GetPointerv)(GL_FOG_COORDINATE_ARRAY_POINTER, &ptr);
    CHECK(ptr == (GLvoid *)fb && err() == GL_NO_ERROR);
    CHECK(G(IsEnabled)(GL_SECONDARY_COLOR_ARRAY) && G(IsEnabled)(GL_FOG_COORDINATE_ARRAY));
    /* glArrayElement of an array of four: alpha 1 as glSecondaryColor3 makes it */
    cs.size = 4; cs.type = GL_UNSIGNED_BYTE; cs.pad = 0;
    sf_draws(&cs, 0, 1, &fs, 0, 1, FMT_UB4, 4, FMT_F1, 4);
    G(Begin)(GL_POINTS);
    G(ArrayElement)(3);
    G(End)();
    G(Flush)();
    {
        GLfloat c[4];
        struct gl_arr_elem el;
        G(GetFloatv)(GL_CURRENT_SECONDARY_COLOR, c);
        gl_arr_element(C, 3, &el);
        CHECK(err() == GL_NO_ERROR && c[0] == col_byte(GL_UNSIGNED_BYTE, 3, 0) / 255.0f && c[3] == 1.0f &&
              el.scolor[3] == 1.0f && el.scolor[1] == col_byte(GL_UNSIGNED_BYTE, 3, 1) / 255.0f);
        G(GetIntegerv)(GL_SECONDARY_COLOR_ARRAY_SIZE, v);
        CHECK(v[0] == 4);
    }
    cs.size = 3; cs.type = GL_SHORT;
    sf_draws(&cs, 0, 1, &fs, 0, 1, FMT_UB4, 4, FMT_F1, 4);
    /* the refusals (2.8): a size outside 3 and 4, a negative stride, a type outside table 2.4 */
    X(SecondaryColorPointer)(2, GL_FLOAT, 0, sb);
    CHECK(err() == GL_INVALID_VALUE);
    X(SecondaryColorPointer)(5, GL_FLOAT, 0, sb);
    CHECK(err() == GL_INVALID_VALUE);
    X(SecondaryColorPointer)(3, GL_FLOAT, -4, sb);
    CHECK(err() == GL_INVALID_VALUE);
    X(SecondaryColorPointer)(3, GL_BITMAP, 0, sb);
    CHECK(err() == GL_INVALID_ENUM);
    X(FogCoordPointer)(GL_SHORT, 0, fb);
    CHECK(err() == GL_INVALID_ENUM);
    X(FogCoordPointer)(GL_FLOAT, -1, fb);
    CHECK(err() == GL_INVALID_VALUE);
    G(GetIntegerv)(GL_SECONDARY_COLOR_ARRAY_TYPE, v);
    G(GetIntegerv)(GL_FOG_COORDINATE_ARRAY_TYPE, v + 1);
    CHECK(v[0] == GL_SHORT && v[1] == GL_DOUBLE);       /* unchanged */
    /* glInterleavedArrays turns both off (2.8) */
    {
        static GLfloat block[4 * 3];
        G(InterleavedArrays)(GL_V3F, 0, block);
        CHECK(!G(IsEnabled)(GL_SECONDARY_COLOR_ARRAY) && !G(IsEnabled)(GL_FOG_COORDINATE_ARRAY) && err() == GL_NO_ERROR);
    }
    /* the client attribute stack (GL_CLIENT_VERTEX_ARRAY_BIT) */
    X(SecondaryColorPointer)(3, GL_UNSIGNED_INT, 12, sb);
    G(EnableClientState)(GL_SECONDARY_COLOR_ARRAY);
    G(PushClientAttrib)(GL_CLIENT_VERTEX_ARRAY_BIT);
    X(SecondaryColorPointer)(3, GL_FLOAT, 0, fb);
    G(DisableClientState)(GL_SECONDARY_COLOR_ARRAY);
    G(PopClientAttrib)();
    G(GetIntegerv)(GL_SECONDARY_COLOR_ARRAY_TYPE, v);
    G(GetIntegerv)(GL_SECONDARY_COLOR_ARRAY_STRIDE, v + 1);
    G(GetPointerv)(GL_SECONDARY_COLOR_ARRAY_POINTER, &ptr);
    CHECK(err() == GL_NO_ERROR && v[0] == GL_UNSIGNED_INT && v[1] == 12 && ptr == (GLvoid *)sb &&
          G(IsEnabled)(GL_SECONDARY_COLOR_ARRAY));
    G(DisableClientState)(GL_SECONDARY_COLOR_ARRAY);
    G(DisableClientState)(GL_FOG_COORDINATE_ARRAY);
    G(DisableClientState)(GL_VERTEX_ARRAY);
    sum_fog_on(0);
    CHECK(err() == GL_NO_ERROR);
}

int main(void)
{
    setup_opts = GL_OPT_EXT_TEST;       /* units, ranges and locks before their caps rows */
    CHECK(setup(64, 48, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    G(Disable)(GL_DITHER);
    formats();
    raw_or_converted();
    interleaved();
    array_element();
    state_errors();
    locked();
    kicked();
    copied_at_kick();
    big();
    multidraw();
    scolor_fog();
    CHECK(F.bad_headers == 0);
    teardown();
    /* without the option the extension entries and enums are there only
     * when caps.c reports them (rule 1) */
    setup_opts = 0;
    CHECK(setup(16, 16, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    {
        int cva = gl_caps_has_ext("GL_EXT_compiled_vertex_array"), dre = gl_caps_has_ext("GL_EXT_draw_range_elements");
        GLint v = 7;
        CHECK((gl_drv_get_proc("glLockArraysEXT") != NULL) == cva &&
              (gl_drv_get_proc("glDrawRangeElements") != NULL) == dre &&
              (gl_drv_get_proc("glActiveTextureARB") != NULL) == gl_caps_has_ext("GL_ARB_multitexture"));
        G(GetIntegerv)(GL_ARRAY_ELEMENT_LOCK_COUNT_EXT, &v);
        CHECK(cva ? err() == GL_NO_ERROR && v == 0 : err() == GL_INVALID_ENUM && v == 7);
    }
    teardown();
    setup_opts = GL_OPT_EXT_TEST;
    CHECK(setup(16, 16, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    CHECK(gl_drv_get_proc("glLockArraysEXT") == (gl_proc)X(LockArraysEXT) &&
          gl_drv_get_proc("glDrawRangeElementsEXT") == gl_ext_table[GL_X_DrawRangeElementsEXT] &&
          gl_drv_get_proc("glDrawRangeElementsARB") == NULL);
    CHECK(strlen((const char *)G(GetString)(GL_EXTENSIONS)) < 1024);  /* the reported rows only (test_gl_table) */
    teardown();
    return done("test_gl_arrays");
}
