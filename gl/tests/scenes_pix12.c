/* SPDX-License-Identifier: MIT */
/*
 * scenes_pix12.c - the scenes of the pixels of GL 1.2
 * (docs/plans/gl13-plan.md WP1, section 5; GL 1.2.1 3.6.4, 4.3.2, tables
 * 3.8-3.12 and 4.7): `packed` (the twelve packed types through every image
 * command: teximage, drawpix, read, getteximage, swap, pairing, list) and
 * `pixstore/images` (GL_UNPACK/PACK_SKIP_IMAGES and _IMAGE_HEIGHT as state;
 * their effect on three-dimensional images is WP3's tex3d scenes').
 * Written against the GL API and judged against GL's rules
 * (scenes_int.h); a scene asks gls_core for its version first and prints
 * "not offered" without a check when it is not in force.
 *
 * The model of a packed group is the specification's: field k of N bits
 * holds the value v, the component is v / (2^N - 1) (3.6.4), and table
 * 3.12 says which component a field is (R, G, B, A; B, G, R, A for
 * GL_BGRA); a component goes out as (2^N - 1) c to the nearest (table
 * 4.7). The scenes' own table of the fields is written from tables
 * 3.9-3.11 as the specification draws them.
 */
#include "scenes_int.h"
#include <string.h>                     /* memcpy, memset, memcmp: hal32/crt.c in gltest */

/* ------------------------------------------------------------ the packed types */

static const struct {
    GLenum type;
    const char *name;
    int size, n;                        /* the element's bytes, its fields */
    int hi[4], lo[4];                   /* each field's most and least significant bit */
} pk[12] = {
    { GL_UNSIGNED_BYTE_3_3_2, "3_3_2", 1, 3, { 7, 4, 1, 0 }, { 5, 2, 0, 0 } },
    { GL_UNSIGNED_BYTE_2_3_3_REV, "2_3_3_REV", 1, 3, { 2, 5, 7, 0 }, { 0, 3, 6, 0 } },
    { GL_UNSIGNED_SHORT_5_6_5, "5_6_5", 2, 3, { 15, 10, 4, 0 }, { 11, 5, 0, 0 } },
    { GL_UNSIGNED_SHORT_5_6_5_REV, "5_6_5_REV", 2, 3, { 4, 10, 15, 0 }, { 0, 5, 11, 0 } },
    { GL_UNSIGNED_SHORT_4_4_4_4, "4_4_4_4", 2, 4, { 15, 11, 7, 3 }, { 12, 8, 4, 0 } },
    { GL_UNSIGNED_SHORT_4_4_4_4_REV, "4_4_4_4_REV", 2, 4, { 3, 7, 11, 15 }, { 0, 4, 8, 12 } },
    { GL_UNSIGNED_SHORT_5_5_5_1, "5_5_5_1", 2, 4, { 15, 10, 5, 0 }, { 11, 6, 1, 0 } },
    { GL_UNSIGNED_SHORT_1_5_5_5_REV, "1_5_5_5_REV", 2, 4, { 4, 9, 14, 15 }, { 0, 5, 10, 15 } },
    { GL_UNSIGNED_INT_8_8_8_8, "8_8_8_8", 4, 4, { 31, 23, 15, 7 }, { 24, 16, 8, 0 } },
    { GL_UNSIGNED_INT_8_8_8_8_REV, "8_8_8_8_REV", 4, 4, { 7, 15, 23, 31 }, { 0, 8, 16, 24 } },
    { GL_UNSIGNED_INT_10_10_10_2, "10_10_10_2", 4, 4, { 31, 21, 11, 1 }, { 22, 12, 2, 0 } },
    { GL_UNSIGNED_INT_2_10_10_10_REV, "2_10_10_10_REV", 4, 4, { 9, 19, 29, 31 }, { 0, 10, 20, 30 } },
};

/* the type and format pairs of table 3.8: the three-field types with
 * GL_RGB, the four-field ones with GL_RGBA and GL_BGRA */
#define NPAIRS 20
static void pair_of(int i, int *t, GLenum *f)
{
    if (i < 4) {
        *t = i;
        *f = GL_RGB;
    } else {
        *t = 4 + (i - 4) / 2;
        *f = (i - 4) % 2 ? GL_BGRA : GL_RGBA;
    }
}

static unsigned long fmax_of(int t, int k)
{
    return (1ul << (pk[t].hi[k] - pk[t].lo[k] + 1)) - 1ul;
}

/* the component (0 R .. 3 A) field k of a group of format f is (table 3.12) */
static int comp_of(GLenum f, int k)
{
    return f == GL_BGRA && k < 3 ? 2 - k : k;
}

/* the element with field values v[] (by component) at o, swapped or not (table 3.7) */
static void put_elem(int t, GLenum f, const unsigned long *v, int swap, unsigned char *o)
{
    unsigned long u = 0;
    int k;
    for (k = 0; k < pk[t].n; k++) u |= v[comp_of(f, k)] << pk[t].lo[k];
    for (k = 0; k < pk[t].size; k++) o[swap ? pk[t].size - 1 - k : k] = (unsigned char)(u >> (8 * k));
}

/* the field values (by component) of the element at p */
static void get_elem(int t, GLenum f, const unsigned char *p, int swap, unsigned long *v)
{
    unsigned long u = 0;
    int k;
    for (k = 0; k < pk[t].size; k++) u |= (unsigned long)p[swap ? pk[t].size - 1 - k : k] << (8 * k);
    v[3] = 0;
    for (k = 0; k < pk[t].n; k++) v[comp_of(f, k)] = (u >> pk[t].lo[k]) & fmax_of(t, k);
}

/* field values of group (i, j) of pattern `seed`, 0 and the maximum among them */
static void pat_fields(int t, GLenum f, int i, int j, int seed, unsigned long *v)
{
    int k;
    v[3] = 0;
    for (k = 0; k < pk[t].n; k++) {
        unsigned long m = fmax_of(t, k), x = (unsigned long)(i * 7 + j * 13 + k * 29 + seed * 3);
        int c = comp_of(f, k);
        v[c] = x % 5 == 0 ? 0 : x % 5 == 1 ? m : (x * 2654435761ul >> 7) % (m + 1);
    }
}

/* the colour GL makes of field values v (3.6.4; alpha 1 without a fourth field) */
static void colour_of(int t, GLenum f, const unsigned long *v, double *c)
{
    int k;
    c[3] = 1.0;
    for (k = 0; k < pk[t].n; k++) c[comp_of(f, k)] = (double)v[comp_of(f, k)] / (double)fmax_of(t, k);
}

static unsigned char client[64 * 64 * 4 + 512];
static unsigned char client2[64 * 64 * 4 + 512];
static double cols[64 * 64][4];

/* a w x h image of pattern seed in type t, format f into `client` with
 * rows padded to the unpack alignment of 4, its colours in cols */
static void put_image(int t, GLenum f, int w, int h, int seed, int swap)
{
    int i, j, stride = (w * pk[t].size + 3) / 4 * 4;
    memset(client, 0xee, sizeof client);
    for (j = 0; j < h; j++)
        for (i = 0; i < w; i++) {
            unsigned long v[4];
            pat_fields(t, f, i, j, seed, v);
            put_elem(t, f, v, swap, client + j * stride + i * pk[t].size);
            colour_of(t, f, v, cols[j * w + i]);
        }
}

static int nearf(double a, double b, double tol)
{
    double d = a - b;
    return d <= tol && d >= -tol;
}

/* the GL error now, cleared */
static GLenum err(struct gls *e)
{
    GLenum r = e->gl.GetError(), x;
    while ((x = e->gl.GetError()) != GL_NO_ERROR) (void)x;
    return r;
}

static const double frag_c[4] = { 96 / 255.0, 160 / 255.0, 224 / 255.0, 192 / 255.0 };
static const double env_c[4] = { 1.0, 64 / 255.0, 32 / 255.0, 128 / 255.0 };
static const int bg_c[4] = { 64, 128, 32, 64 };

/* ------------------------------------------------------------ packed */

/* 3.8.1 with 3.6.4: each type in each format of table 3.8 into an RGBA and
 * an RGB texture, 4 x 4 texels drawn texel for pixel with GL_REPLACE and
 * blended with their alpha over the background (alpha shows without
 * alpha bits too) */
static void s_packed_teximage(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static struct mt m;
    int p, in, drawn = 0;
    if (!gls_core(e, 12)) return;
    gls_clear_to(e, bg_c[0], bg_c[1], bg_c[2], bg_c[3]);
    g->Enable(GL_TEXTURE_2D);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    g->Enable(GL_BLEND);
    g->BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    g->Color4f((GLfloat)frag_c[0], (GLfloat)frag_c[1], (GLfloat)frag_c[2], (GLfloat)frag_c[3]);
    for (p = 0; p < NPAIRS; p++)
        for (in = 0; in < 2; in++) {
            int t, cell = p * 2 + in, per = (e->w - 1) / 5, x = 1 + (cell % per) * 5, y = 1 + (cell / per) * 5, j, k;
            GLenum f;
            if (y + 4 > e->h) continue;
            pair_of(p, &t, &f);
            put_image(t, f, 4, 4, cell, 0);
            gls_mt_init(&m, 4, 4, in ? MB_RGB : MB_RGBA);
            m.minf = m.magf = GL_NEAREST;
            for (j = 0; j < 16; j++) {
                for (k = 0; k < 4; k++) m.tx[0][j * 4 + k] = (unsigned char)(cols[j][k] * 255.0 + 0.5);
                if (in) m.tx[0][j * 4 + 3] = 255;
            }
            g->BindTexture(GL_TEXTURE_2D, 1300 + (GLuint)cell);
            gls_tex_params(e, &m);
            g->TexImage2D(GL_TEXTURE_2D, 0, in ? GL_RGB : GL_RGBA, 4, 4, 0, f, pk[t].type, client);
            gls_tquad(e, x, y, x + 4, y + 4, 0, 0, 1, 1);
            gls_m_tquad(e, &m, x, y, x + 4, y + 4, 0, 0, 1, 1, 0, GL_REPLACE, frag_c, env_c, bg_c, 2);
            drawn++;
        }
    g->Disable(GL_BLEND);
    g->Disable(GL_TEXTURE_2D);
    gls_expect_error(e, GL_NO_ERROR, "glTexImage2D");
    gls_check(e, drawn == 2 * NPAIRS ? "12 types in 20 pairs into RGBA and RGB textures" : "the pairs that fit");
    /* a sub-image of 5_6_5_REV into an RGB texture and of 1_5_5_5_REV into an RGBA one */
    {
        static const GLuint names[2] = { 1360, 1361 };
        unsigned long v[4] = { 0, 0, 0, 0 };
        int s;
        gls_clear_to(e, bg_c[0], bg_c[1], bg_c[2], bg_c[3]);
        g->Enable(GL_TEXTURE_2D);
        for (s = 0; s < 2; s++) {
            int t = s ? 7 : 3, i, k, x = 2 + s * 8;
            GLenum f = s ? GL_BGRA : GL_RGB;
            put_image(t, f, 4, 4, 40 + s, 0);
            gls_mt_init(&m, 4, 4, s ? MB_RGBA : MB_RGB);
            m.minf = m.magf = GL_NEAREST;
            for (i = 0; i < 16; i++)
                for (k = 0; k < 4; k++) m.tx[0][i * 4 + k] = (unsigned char)(k == 3 && !s ? 255 : cols[i][k] * 255.0 + 0.5);
            g->BindTexture(GL_TEXTURE_2D, names[s]);
            gls_tex_params(e, &m);
            g->TexImage2D(GL_TEXTURE_2D, 0, s ? GL_RGBA : GL_RGB, 4, 4, 0, f, pk[t].type, client);
            /* a 2 x 2 block at (1, 2): 2 elements a row, rows padded to 4 bytes */
            for (i = 0; i < 4; i++) {
                double c[4];
                v[0] = (unsigned long)i * 5 % (fmax_of(t, 0) + 1);
                v[1] = fmax_of(t, 1) - (unsigned long)i;
                v[2] = (unsigned long)(i * 3 + 1);
                v[3] = s ? (unsigned long)(i & 1) : 0;
                put_elem(t, f, v, 0, client2 + (i / 2) * 4 + (i % 2) * pk[t].size);
                colour_of(t, f, v, c);
                for (k = 0; k < 4; k++)
                    m.tx[0][((2 + i / 2) * 4 + 1 + i % 2) * 4 + k] = (unsigned char)(k == 3 && !s ? 255 : c[k] * 255.0 + 0.5);
            }
            g->TexSubImage2D(GL_TEXTURE_2D, 0, 1, 2, 2, 2, f, pk[t].type, client2);
            gls_tquad(e, x, 3, x + 4, 7, 0, 0, 1, 1);
            gls_m_tquad(e, &m, x, 3, x + 4, 7, 0, 0, 1, 1, 0, GL_REPLACE, frag_c, env_c, NULL, 2);
        }
        g->Disable(GL_TEXTURE_2D);
        gls_expect_error(e, GL_NO_ERROR, "glTexSubImage2D");
        gls_check(e, "sub-images of 5_6_5_REV and 1_5_5_5_REV");
        g->DeleteTextures(2, names);
    }
    for (p = 0; p < 2 * NPAIRS; p++) {
        GLuint n = 1300 + (GLuint)p;
        g->DeleteTextures(1, &n);
    }
}

/* a type with a field of 5 or 6 bits (5_6_5, 5_5_5_1 and their _REV):
 * the ones whose c / (2^N - 1) widened to 8 bits differs from the
 * replication of the field's bits at some values */
static int has_56(int t)
{
    return t == 2 || t == 3 || t == 6 || t == 7;
}

/* 3.6.4: glDrawPixels of each type in each format of table 3.8; the types
 * with fields of 5 and 6 bits judged apart */
static void s_packed_drawpix(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    int pass;
    if (!gls_core(e, 12)) return;
    for (pass = 0; pass < 2; pass++) {
        int p, drawn = 0, want = 0;
        gls_clear_to(e, 0, 0, 64, 255);
        for (p = 0; p < NPAIRS; p++) {
            int t, per = (e->w - 1) / 6, x = 1 + (p % per) * 6, y = 1 + (p / per) * 5, i, j;
            GLenum f;
            pair_of(p, &t, &f);
            if (has_56(t) != pass) continue;
            want++;
            if (y + 4 > e->h) continue;
            put_image(t, f, 5, 4, p, 0);
            g->RasterPos2i(x, y);
            g->DrawPixels(5, 4, f, pk[t].type, client);
            for (j = 0; j < 4; j++)
                for (i = 0; i < 5; i++) gls_m_set(e, x + i, y + j, cols[j * 5 + i], 1);
            drawn++;
        }
        gls_expect_error(e, GL_NO_ERROR, "glDrawPixels");
        if (pass) gls_check(e, drawn == want ? "fields of 5 and 6 bits: 4 types in 6 pairs" : "fields of 5 and 6 bits");
        else gls_check(e, drawn == want ? "8 types in 14 pairs" : "the pairs that fit");
    }
}

/* the stride of a row of w elements of s bytes under alignment a (table 3.1) */
static int stride_of(int w, int s, int a)
{
    return s >= a ? w * s : (w * s + a - 1) / a * a;
}

/* 4.3.2, table 4.7: the drawable read in each type and format of table
 * 3.8, under alignments 1 and 8 and a row length. A component stored in
 * m bits is q / (2^m - 1) (4.3.2 "Conversion of RGBA values"); at fewer
 * than 8 bits the byte glReadPixels gives is a rounding of it, so a field
 * may be one step off where the two lie on either side of an edge */
static void s_packed_read(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    const int rx = 3, ry = 2, rw = 13, rh = 5;
    int p, x, y, k, wrong = 0, cases = 0;
    if (!gls_core(e, 12)) return;
    gls_clear_to(e, 0, 0, 0, 255);
    for (y = 0; y < 8; y++)                     /* cells of 2 x 1 pixels in the palette's colours, each its own alpha */
        for (x = 0; x < 9; x++) {
            double c[4];
            GLubyte b[4];
            gls_colour_of(x * 3 + y * 5, c, b);
            b[3] = gls_pal[(x + y * 2) % 6];
            gls_col(e, b);
            g->Begin(GL_QUADS);
            gls_vtx(e, 2 * x + 1, y + 1); gls_vtx(e, 2 * x + 3, y + 1); gls_vtx(e, 2 * x + 3, y + 2); gls_vtx(e, 2 * x + 1, y + 2);
            g->End();
        }
    g->Color4ub(255, 255, 255, 255);
    gls_read_all(e);
    for (p = 0; p < NPAIRS; p++) {
        int t, a;
        GLenum f;
        pair_of(p, &t, &f);
        for (a = 1; a <= 8; a *= 8) {
            int len = a == 8 ? rw + 3 : 0, stride = stride_of(len ? len : rw, pk[t].size, a);
            memset(client, 0xcd, sizeof client);
            g->PixelStorei(GL_PACK_ALIGNMENT, a);
            g->PixelStorei(GL_PACK_ROW_LENGTH, len);
            g->ReadPixels(rx, ry, rw, rh, f, pk[t].type, client);
            cases++;
            for (y = 0; y < rh; y++)
                for (x = 0; x < rw; x++) {
                    const GLubyte *px = &gls_got[((ry + y) * e->w + rx + x) * 4];
                    unsigned long v[4];
                    get_elem(t, f, client + y * stride + x * pk[t].size, 0, v);
                    for (k = 0; k < pk[t].n; k++) {
                        int c = comp_of(f, k), bits = gls_bits_of(e, c);
                        double m = (double)fmax_of(t, k), want;
                        if (bits == 0) want = m;                                /* no alpha bits: alpha 1 */
                        else if (bits < 8) want = (double)(int)(px[c] * ((1 << bits) - 1) / 255.0 + 0.5) / ((1 << bits) - 1) * m;
                        else want = px[c] / 255.0 * m;
                        if (!nearf((double)v[c], want, bits && bits < 8 ? 1.0 : 0.5 + 1e-6)) {
                            if (!wrong)
                                gls_note(e, "%s format %x alignment %d pixel %d,%d component %d: %u, want %d/100", pk[t].name,
                                         f, a, x, y, c, (unsigned)v[c], (int)(want * 100.0));
                            wrong++;
                        }
                    }
                    /* the bytes after the last group of a row are not written */
                    if (x == rw - 1 && stride > rw * pk[t].size && client[y * stride + rw * pk[t].size] != 0xcd) wrong++;
                }
        }
    }
    g->PixelStorei(GL_PACK_ALIGNMENT, 4);
    g->PixelStorei(GL_PACK_ROW_LENGTH, 0);
    gls_expect_error(e, GL_NO_ERROR, "glReadPixels");
    gls_say(e, !wrong, "12 types in 20 pairs, alignments 1 and 8", "%d components wrong in %d reads", wrong, cases);
}

/* 6.1.4: glGetTexImage of an RGBA8 and an RGB8 texture in each type and
 * format of table 3.8, without pixel transfer (a scale set meanwhile
 * changes nothing); an RGB texture's alpha is 1 */
static void s_packed_getteximage(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLuint names[2] = { 1370, 1371 };
    static GLubyte tex[2][8 * 4];
    int p, i, k, n, wrong = 0, wrong10 = 0;
    if (!gls_core(e, 12)) return;
    for (n = 0; n < 2; n++) {
        for (i = 0; i < 8 * 4; i++) tex[n][i] = (GLubyte)((i * 53 + n * 101 + 7) & 255);
        tex[n][0] = 0; tex[n][1] = 255;
        g->BindTexture(GL_TEXTURE_2D, names[n]);
        g->TexImage2D(GL_TEXTURE_2D, 0, n ? GL_RGB8 : GL_RGBA8, 4, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, tex[n]);
        if (n) for (i = 0; i < 8; i++) tex[n][i * 4 + 3] = 255;
    }
    g->PixelTransferf(GL_RED_SCALE, 0.5f);
    for (n = 0; n < 2; n++) {
        g->BindTexture(GL_TEXTURE_2D, names[n]);
        for (p = 0; p < NPAIRS; p++) {
            int t;
            GLenum f;
            pair_of(p, &t, &f);
            memset(client, 0xcd, 64);
            g->PixelStorei(GL_PACK_ALIGNMENT, 1);
            g->GetTexImage(GL_TEXTURE_2D, 0, f, pk[t].type, client);
            for (i = 0; i < 8; i++) {
                unsigned long v[4];
                get_elem(t, f, client + i * pk[t].size, 0, v);
                for (k = 0; k < pk[t].n; k++) {
                    int c = comp_of(f, k);
                    double want = tex[n][i * 4 + c] / 255.0 * (double)fmax_of(t, k);
                    if (!nearf((double)v[c], want, 0.5 + 1e-6)) {
                        int *w = fmax_of(t, k) > 255 ? &wrong10 : &wrong;
                        if (!*w)
                            gls_note(e, "%s format %x texture %d texel %d component %d: %u, want %d/100", pk[t].name, f, n, i,
                                     c, (unsigned)v[c], (int)(want * 100.0));
                        (*w)++;
                    }
                }
            }
            if (client[8 * pk[t].size] != 0xcd) wrong++;
        }
    }
    g->PixelTransferf(GL_RED_SCALE, 1.0f);
    g->PixelStorei(GL_PACK_ALIGNMENT, 4);
    gls_expect_error(e, GL_NO_ERROR, "glGetTexImage");
    gls_say(e, !wrong, "RGBA8 and RGB8 in 12 types, 20 pairs", "%d components of up to 8 bits wrong", wrong);
    gls_say(e, !wrong10, "10-bit fields", "%d components of 10 bits wrong", wrong10);
    g->DeleteTextures(2, names);
}

/* 3.6.4, table 3.7: GL_UNPACK_SWAP_BYTES swaps a packed element before
 * its fields are taken (2- and 4-byte types; the 1-byte ones are as they
 * are), GL_PACK_SWAP_BYTES the element written */
static void s_packed_swap(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const int dt[6] = { 0, 4, 5, 9, 10, 11 };             /* 3_3_2, 4_4_4_4(_REV), 8_8_8_8_REV, 10_10_10_2(_REV) */
    static const int rt[6] = { 1, 2, 7, 8, 10, 11 };             /* read: 2_3_3_REV, 5_6_5, 1_5_5_5_REV, 8_8_8_8, ... */
    static struct mt m;
    static const GLuint name = 1380;
    int i, j, k, x, wrong = 0;
    if (!gls_core(e, 12)) return;
    gls_clear_to(e, 0, 0, 64, 255);
    g->PixelStorei(GL_UNPACK_SWAP_BYTES, 1);
    for (i = 0; i < 6; i++) {
        int t = dt[i], px = 1 + i * 7;
        GLenum f = pk[t].n == 3 ? GL_RGB : i % 2 ? GL_BGRA : GL_RGBA;
        if (px + 5 > e->w) continue;
        put_image(t, f, 5, 4, 60 + i, 1);
        g->RasterPos2i(px, 2);
        g->DrawPixels(5, 4, f, pk[t].type, client);
        for (j = 0; j < 4; j++)
            for (k = 0; k < 5; k++) gls_m_set(e, px + k, 2 + j, cols[j * 5 + k], 1);
    }
    /* textures of swapped 1_5_5_5_REV and 5_6_5 texels */
    g->Enable(GL_TEXTURE_2D);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    for (i = 0; i < 2; i++) {
        int t = i ? 2 : 7;
        GLenum f = i ? GL_RGB : GL_BGRA;
        put_image(t, f, 4, 4, 70 + i, 1);
        gls_mt_init(&m, 4, 4, MB_RGBA);
        m.minf = m.magf = GL_NEAREST;
        for (j = 0; j < 16; j++)
            for (k = 0; k < 4; k++) m.tx[0][j * 4 + k] = (unsigned char)(cols[j][k] * 255.0 + 0.5);
        g->BindTexture(GL_TEXTURE_2D, name);
        gls_tex_params(e, &m);
        g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 4, 4, 0, f, pk[t].type, client);
        gls_tquad(e, 2 + i * 6, 8, 6 + i * 6, 12, 0, 0, 1, 1);
        gls_m_tquad(e, &m, 2 + i * 6, 8, 6 + i * 6, 12, 0, 0, 1, 1, 0, GL_REPLACE, frag_c, env_c, NULL, 2);
    }
    g->PixelStorei(GL_UNPACK_SWAP_BYTES, 0);
    g->Disable(GL_TEXTURE_2D);
    gls_expect_error(e, GL_NO_ERROR, "swapped images");
    gls_check(e, "glDrawPixels and glTexImage2D of swapped elements");
    g->DeleteTextures(1, &name);
    /* the same read with and without GL_PACK_SWAP_BYTES: every element's bytes reversed */
    g->PixelStorei(GL_PACK_ALIGNMENT, 1);
    for (i = 0; i < 6; i++) {
        int t = rt[i], s = pk[t].size;
        GLenum f = pk[t].n == 3 ? GL_RGB : i % 2 ? GL_RGBA : GL_BGRA;
        g->ReadPixels(1, 2, 12, 2, f, pk[t].type, client);
        g->PixelStorei(GL_PACK_SWAP_BYTES, 1);
        g->ReadPixels(1, 2, 12, 2, f, pk[t].type, client2);
        g->PixelStorei(GL_PACK_SWAP_BYTES, 0);
        for (x = 0; x < 24; x++)
            for (k = 0; k < s; k++)
                if (client[x * s + k] != client2[x * s + s - 1 - k]) wrong++;
    }
    g->PixelStorei(GL_PACK_ALIGNMENT, 4);
    gls_expect_error(e, GL_NO_ERROR, "glReadPixels");
    gls_say(e, !wrong, "glReadPixels of swapped elements", "%d bytes not swapped", wrong);
}

/* 3.6.4 table 3.8: "the number of components per packed pixel ... must
 * match the number of components per group indicated by the format":
 * GL_INVALID_OPERATION in every command that takes pixel data, which
 * then does nothing (an unknown format stays GL_INVALID_ENUM) */
static void s_packed_pairing(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLuint name = 1390;
    static const GLenum other[6] = { GL_RGBA, GL_BGRA, GL_BGR, GL_LUMINANCE, GL_ALPHA, GL_LUMINANCE_ALPHA };
    static const GLenum other4[6] = { GL_RGB, GL_BGR, GL_RED, GL_LUMINANCE, GL_LUMINANCE_ALPHA, GL_ALPHA };
    static GLubyte img[4 * 4 * 4];
    int t, i, bad = 0, untouched = 1;
    if (!gls_core(e, 12)) return;
    memset(img, 0x5a, sizeof img);
    gls_clear_to(e, 0, 0, 64, 255);
    g->BindTexture(GL_TEXTURE_2D, name);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    g->RasterPos2i(3, 3);
    for (t = 0; t < 12; t++)
        for (i = 0; i < 6; i++) {
            GLenum f = pk[t].n == 3 ? other[i] : other4[i], ty = pk[t].type;
            g->DrawPixels(2, 2, f, ty, img);
            if (err(e) != GL_INVALID_OPERATION) bad++;
            g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, f, ty, img);
            if (err(e) != GL_INVALID_OPERATION) bad++;
            g->TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 1, 1, f, ty, img);
            if (err(e) != GL_INVALID_OPERATION) bad++;
            g->TexImage1D(GL_TEXTURE_1D, 0, GL_RGBA, 2, 0, f, ty, img);
            if (err(e) != GL_INVALID_OPERATION) bad++;
            memset(client, 0xcd, 64);
            g->ReadPixels(0, 0, 2, 2, f, ty, client);
            if (err(e) != GL_INVALID_OPERATION) bad++;
            g->GetTexImage(GL_TEXTURE_2D, 0, f, ty, client);
            if (err(e) != GL_INVALID_OPERATION) bad++;
            if (client[0] != 0xcd || client[63] != 0xcd) untouched = 0;
        }
    gls_say(e, !bad, "a format of other components", "%d of 432 commands without GL_INVALID_OPERATION", bad);
    /* the index and depth formats */
    for (t = 0; t < 12; t += 3) {
        g->DrawPixels(2, 2, GL_COLOR_INDEX, pk[t].type, img);
        if (err(e) != GL_INVALID_OPERATION) bad++;
        g->DrawPixels(2, 2, GL_STENCIL_INDEX, pk[t].type, img);
        if (err(e) != GL_INVALID_OPERATION) bad++;
        g->DrawPixels(2, 2, GL_DEPTH_COMPONENT, pk[t].type, img);
        if (err(e) != GL_INVALID_OPERATION) bad++;
        g->ReadPixels(0, 0, 2, 2, GL_STENCIL_INDEX, pk[t].type, client);
        if (err(e) != GL_INVALID_OPERATION) bad++;
        g->ReadPixels(0, 0, 2, 2, GL_DEPTH_COMPONENT, pk[t].type, client);
        if (err(e) != GL_INVALID_OPERATION) bad++;
        g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, GL_COLOR_INDEX, pk[t].type, img);
        if (err(e) != GL_INVALID_OPERATION) bad++;
        if (client[0] != 0xcd) untouched = 0;
    }
    gls_say(e, !bad, "index and depth formats", "%d commands without GL_INVALID_OPERATION", bad);
    g->DrawPixels(2, 2, 0x1234, GL_UNSIGNED_SHORT_5_6_5, img);
    gls_expect_error(e, GL_INVALID_ENUM, "no format");
    g->ReadPixels(0, 0, 2, 2, GL_RGBA, 0x8369, client);
    gls_expect_error(e, GL_INVALID_ENUM, "the enum after GL_UNSIGNED_INT_2_10_10_10_REV");
    gls_say(e, untouched, "nothing written", "%s", untouched ? "client memory untouched" : "client memory written");
    /* the picture: nothing drawn, the texture as it was */
    g->Enable(GL_TEXTURE_2D);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    gls_tquad(e, 10, 10, 12, 12, 0, 0, 1, 1);
    g->Disable(GL_TEXTURE_2D);
    {
        double c[4] = { 0x5a / 255.0, 0x5a / 255.0, 0x5a / 255.0, 0x5a / 255.0 };
        int x, y;
        for (y = 10; y < 12; y++)
            for (x = 10; x < 12; x++) gls_m_set(e, x, y, c, 1);
    }
    gls_check(e, "no pixel drawn, the texture unchanged");
    g->DeleteTextures(1, &name);
}

/* 5.4 with 3.6.4: packed images compiled into a list are taken under the
 * unpack state of that moment (swapped bytes, a row length, skips) and
 * drawn by the list after client memory and the state changed; a pairing
 * error compiled is raised when the list runs */
static void s_packed_list(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static struct mt m;
    static const GLuint name = 1395;
    GLuint list;
    int i, j, k, stride;
    GLenum e1, e2;
    if (!gls_core(e, 12)) return;
    gls_clear_to(e, 0, 0, 64, 255);
    list = g->GenLists(1);
    /* a 5 x 4 image of 4_4_4_4 in BGRA, swapped, inside a row of 7 elements after 1 row and 2 groups */
    stride = 7 * 2;
    memset(client, 0xee, sizeof client);
    for (j = 0; j < 4; j++)
        for (i = 0; i < 5; i++) {
            unsigned long v[4];
            pat_fields(4, GL_BGRA, i, j, 80, v);
            put_elem(4, GL_BGRA, v, 1, client + (1 + j) * stride + (2 + i) * 2);
            colour_of(4, GL_BGRA, v, cols[j * 5 + i]);
        }
    /* and a texture of 2_10_10_10_REV in RGBA */
    gls_mt_init(&m, 4, 4, MB_RGBA);
    m.minf = m.magf = GL_NEAREST;
    for (j = 0; j < 16; j++) {
        unsigned long v[4];
        double c[4];
        pat_fields(11, GL_RGBA, j % 4, j / 4, 81, v);
        put_elem(11, GL_RGBA, v, 0, client2 + j * 4);
        colour_of(11, GL_RGBA, v, c);
        for (k = 0; k < 4; k++) m.tx[0][j * 4 + k] = (unsigned char)(c[k] * 255.0 + 0.5);
    }
    g->BindTexture(GL_TEXTURE_2D, name);
    gls_tex_params(e, &m);
    g->NewList(list, GL_COMPILE);
    g->PixelStorei(GL_UNPACK_SWAP_BYTES, 1);                     /* not compiled: in effect at once */
    g->PixelStorei(GL_UNPACK_ROW_LENGTH, 7);
    g->PixelStorei(GL_UNPACK_SKIP_ROWS, 1);
    g->PixelStorei(GL_UNPACK_SKIP_PIXELS, 2);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 2);
    g->RasterPos2i(3, 4);
    g->DrawPixels(5, 4, GL_BGRA, GL_UNSIGNED_SHORT_4_4_4_4, client);
    g->PixelStorei(GL_UNPACK_SWAP_BYTES, 0);
    g->PixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    g->PixelStorei(GL_UNPACK_SKIP_ROWS, 0);
    g->PixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 4, 4, 0, GL_RGBA, GL_UNSIGNED_INT_2_10_10_10_REV, client2);
    g->EndList();
    e1 = err(e);
    memset(client, 0, sizeof client);
    memset(client2, 0, sizeof client2);
    g->PixelStorei(GL_UNPACK_SWAP_BYTES, 1);                     /* the replay's state is the compiled one */
    g->PixelStorei(GL_UNPACK_ROW_LENGTH, 3);
    g->CallList(list);
    g->PixelStorei(GL_UNPACK_SWAP_BYTES, 0);
    g->PixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    for (j = 0; j < 4; j++)
        for (i = 0; i < 5; i++) gls_m_set(e, 3 + i, 4 + j, cols[j * 5 + i], 1);
    g->Enable(GL_TEXTURE_2D);
    g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    gls_tquad(e, 12, 4, 16, 8, 0, 0, 1, 1);
    gls_m_tquad(e, &m, 12, 4, 16, 8, 0, 0, 1, 1, 0, GL_REPLACE, frag_c, env_c, NULL, 2);
    g->Disable(GL_TEXTURE_2D);
    gls_say(e, e1 == GL_NO_ERROR, "compiled", "error %x", e1);
    gls_expect_error(e, GL_NO_ERROR, "glCallList");
    gls_check(e, "a list's packed glDrawPixels and glTexImage2D");
    /* a pairing error: compiled without one, raised by the run */
    g->NewList(list, GL_COMPILE);
    g->DrawPixels(2, 2, GL_RGB, GL_UNSIGNED_SHORT_4_4_4_4, client);
    g->EndList();
    e1 = err(e);
    g->CallList(list);
    e2 = err(e);
    gls_say(e, e1 == GL_NO_ERROR && e2 == GL_INVALID_OPERATION, "a pairing error in a list",
            "compiled: %x, run: %x (want 0, 502)", e1, e2);
    g->DeleteLists(list, 1);
    g->DeleteTextures(1, &name);
}

/* ------------------------------------------------------------ pixstore/images */

/* GL 1.2 table 3.1 and 4.3.2: GL_UNPACK_SKIP_IMAGES, _IMAGE_HEIGHT and
 * their PACK forms: initially 0, set by both forms of glPixelStore (a
 * negative value GL_INVALID_VALUE), answered by every glGet form, in
 * GL_CLIENT_PIXEL_STORE_BIT (not a server group), not compiled into a
 * list; one- and two-dimensional images ignore them */
static void s_pixstore_images(struct gls *e)
{
    const struct gls_gl *g = &e->gl;
    static const GLenum names[4] = { GL_UNPACK_SKIP_IMAGES, GL_UNPACK_IMAGE_HEIGHT, GL_PACK_SKIP_IMAGES,
                                     GL_PACK_IMAGE_HEIGHT };
    GLint v;
    GLfloat f;
    GLboolean b;
    GLuint list;
    int k, bad = 0, i, j, x, y;
    if (!gls_core(e, 12)) return;
    for (k = 0; k < 4; k++) {
        v = -1;
        g->GetIntegerv(names[k], &v);
        if (v != 0) bad++;
        g->PixelStorei(names[k], 5 + k);
        g->GetIntegerv(names[k], &v);
        g->GetFloatv(names[k], &f);
        g->GetBooleanv(names[k], &b);
        if (v != 5 + k || f != (GLfloat)(5 + k) || b != GL_TRUE) bad++;
        g->PixelStoref(names[k], 2.0f);
        g->GetIntegerv(names[k], &v);
        if (v != 2) bad++;
        g->PixelStorei(names[k], -1);
        if (err(e) != GL_INVALID_VALUE) bad++;
        g->GetIntegerv(names[k], &v);
        if (v != 2) bad++;
    }
    gls_expect_error(e, GL_NO_ERROR, "glPixelStore");
    gls_say(e, !bad, "values", "%d of 20 checks wrong", bad);
    /* the attribute stacks */
    bad = 0;
    g->PushClientAttrib(GL_CLIENT_PIXEL_STORE_BIT);
    for (k = 0; k < 4; k++) g->PixelStorei(names[k], 9);
    g->PopClientAttrib();
    for (k = 0; k < 4; k++) {
        g->GetIntegerv(names[k], &v);
        if (v != 2) bad++;
    }
    g->PushAttrib(GL_ALL_ATTRIB_BITS);
    g->PixelStorei(GL_UNPACK_IMAGE_HEIGHT, 7);
    g->PopAttrib();
    g->GetIntegerv(GL_UNPACK_IMAGE_HEIGHT, &v);
    if (v != 7) bad++;
    /* glPixelStore is not compiled into a list (5.4) */
    list = g->GenLists(1);
    g->NewList(list, GL_COMPILE);
    g->PixelStorei(GL_PACK_SKIP_IMAGES, 4);
    g->EndList();
    g->GetIntegerv(GL_PACK_SKIP_IMAGES, &v);
    if (v != 4) bad++;
    g->PixelStorei(GL_PACK_SKIP_IMAGES, 1);
    g->CallList(list);
    g->GetIntegerv(GL_PACK_SKIP_IMAGES, &v);
    if (v != 1) bad++;
    g->DeleteLists(list, 1);
    gls_expect_error(e, GL_NO_ERROR, "the stacks and a list");
    gls_say(e, !bad, "stacks and lists", "%d of 7 checks wrong", bad);
    /* 2D images under skip images 2 and image height 1: drawn, sampled and read as without */
    g->PixelStorei(GL_UNPACK_SKIP_IMAGES, 2);
    g->PixelStorei(GL_UNPACK_IMAGE_HEIGHT, 1);
    g->PixelStorei(GL_PACK_SKIP_IMAGES, 3);
    g->PixelStorei(GL_PACK_IMAGE_HEIGHT, 1);
    gls_clear_to(e, 0, 0, 64, 255);
    put_image(9, GL_RGBA, 5, 4, 90, 0);
    g->RasterPos2i(2, 2);
    g->DrawPixels(5, 4, GL_RGBA, GL_UNSIGNED_INT_8_8_8_8_REV, client);
    for (j = 0; j < 4; j++)
        for (i = 0; i < 5; i++) gls_m_set(e, 2 + i, 2 + j, cols[j * 5 + i], 1);
    {
        static struct mt m;
        static const GLuint name = 1398;
        put_image(2, GL_RGB, 4, 4, 91, 0);
        gls_mt_init(&m, 4, 4, MB_RGB);
        m.minf = m.magf = GL_NEAREST;
        for (j = 0; j < 16; j++)
            for (k = 0; k < 4; k++) m.tx[0][j * 4 + k] = (unsigned char)(k == 3 ? 255 : cols[j][k] * 255.0 + 0.5);
        g->BindTexture(GL_TEXTURE_2D, name);
        gls_tex_params(e, &m);
        g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 4, 4, 0, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, client);
        g->Enable(GL_TEXTURE_2D);
        g->TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
        g->Color4f((GLfloat)frag_c[0], (GLfloat)frag_c[1], (GLfloat)frag_c[2], (GLfloat)frag_c[3]);
        gls_tquad(e, 10, 2, 14, 6, 0, 0, 1, 1);
        g->Color4f(1.0f, 1.0f, 1.0f, 1.0f);
        gls_m_tquad(e, &m, 10, 2, 14, 6, 0, 0, 1, 1, 0, GL_REPLACE, frag_c, env_c, NULL, 2);
        g->Disable(GL_TEXTURE_2D);
        g->DeleteTextures(1, &name);
    }
    gls_expect_error(e, GL_NO_ERROR, "2D images");
    if (gls_check(e, "glDrawPixels and glTexImage2D ignore the unpack image fields")) {
        bad = 0;
        memset(client, 0xcd, sizeof client);
        g->ReadPixels(2, 2, 5, 4, GL_RGBA, GL_UNSIGNED_BYTE, client);
        for (y = 0; y < 4; y++)
            for (x = 0; x < 5; x++)
                if (memcmp(client + (y * 5 + x) * 4, &gls_got[((2 + y) * e->w + 2 + x) * 4], 4)) bad++;
        if (client[5 * 4 * 4] != 0xcd) bad++;
        gls_say(e, !bad, "glReadPixels ignores the pack image fields", "%d of 20 pixels misplaced", bad);
    }
    for (k = 0; k < 4; k++) g->PixelStorei(names[k], 0);
}

const struct gls_scene gls_scenes_pix12[] = {
    { "packed", "teximage", s_packed_teximage },
    { "packed", "drawpix", s_packed_drawpix },
    { "packed", "read", s_packed_read },
    { "packed", "getteximage", s_packed_getteximage },
    { "packed", "swap", s_packed_swap },
    { "packed", "pairing", s_packed_pairing },
    { "packed", "list", s_packed_list },
    { "pixstore", "images", s_pixstore_images },
    { NULL, NULL, NULL },
};

/* before every scene: the state these scenes change back to GL's initial
 * values (the pixel store's image fields while GL 1.2 is in force; the
 * rest of the pixel store is scenes_pixel.c's reset) */
void gls_reset_pix12(struct gls *e)
{
    static const GLenum names[4] = { GL_UNPACK_SKIP_IMAGES, GL_UNPACK_IMAGE_HEIGHT, GL_PACK_SKIP_IMAGES,
                                     GL_PACK_IMAGE_HEIGHT };
    int k;
    if (e->core < 12) return;
    for (k = 0; k < 4; k++) e->gl.PixelStorei(names[k], 0);
}
