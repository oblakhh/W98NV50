/* SPDX-License-Identifier: MIT */
/*
 * scenes_texspeed.c - the speed of texture uploads through the GL API, the
 * same code on the card from Linux (`build/gl-gpu texspeed`) and in the
 * guest (`gltest texspeed`). Not a scene: nothing is drawn or judged, and
 * gls_run does not run it; info lines only ("info texspeed: ...").
 *
 * - Images of 256, 512, 1024 and 2048 a side into GL_RGBA8 (from RGBA
 *   bytes: the plain copy), GL_RGB8 (from RGB bytes: a texel at a time),
 *   GL_LUMINANCE8, RGB DXT1 (encoded by the driver) and DXT5 as raw blocks
 *   (glCompressedTexImage2D, as the games with their own DXT files give
 *   them): each into a new texture (its chain allocated: "new") and into
 *   the same one again ("again"), timed to the call's return and to
 *   glFinish, the least of three; then a 724 x 724 glTexSubImage2D into the
 *   1024 level (rows that are no power of two). The S3TC rows only while
 *   the formats are given.
 * - A game's load: 128 new 256 x 256 GL_RGBA8 textures with their nine
 *   levels given one by one (Quake III's way), timed to glFinish.
 *
 * MB/s are of the client's bytes (the raw blocks' for DXT5).
 */
#include "scenes_int.h"

#define TS_REPS 3

struct ts_fmt {
    const char *name;
    GLint internal;
    GLenum format;
    unsigned bytes;                     /* the client's bytes a texel (raw: 0, a DXT5 block 16 bytes a 4 x 4) */
    int s3tc;
};

static const struct ts_fmt ts_fmts[5] = {
    { "RGBA8", GL_RGBA8, GL_RGBA, 4, 0 },
    { "RGB8", GL_RGB8, GL_RGB, 3, 0 },
    { "L8", GL_LUMINANCE8, GL_LUMINANCE, 1, 0 },
    { "RGB DXT1 (encoded)", 0x83f0, GL_RGB, 3, 1 },
    { "DXT5 (raw blocks)", 0x83f3, 0, 0, 1 },
};

struct ts {
    struct gls *e;
    const unsigned char *img;
    unsigned long long (*us)(void *ctx);
    void *ctx;
};

static unsigned ts_bytes(const struct ts_fmt *f, unsigned s)
{
    return f->bytes ? s * s * f->bytes : s * s;  /* DXT5: 16 bytes a 16 texels */
}

/* MB/s of n bytes in us microseconds, in tenths */
static unsigned ts_rate10(unsigned n, unsigned us)
{
    return us ? (unsigned)((unsigned long long)n * 10u / us) : 0u;
}

/* one level of f, s x s, into the bound texture */
static void ts_image(struct ts *k, const struct ts_fmt *f, GLint level, unsigned s)
{
    const struct gls_gl *g = &k->e->gl;
    if (!f->bytes)
        g->CompressedTexImage2D(GL_TEXTURE_2D, level, (GLenum)f->internal, (GLsizei)s, (GLsizei)s, 0,
                                (GLsizei)ts_bytes(f, s), k->img);
    else
        g->TexImage2D(GL_TEXTURE_2D, level, f->internal, (GLsizei)s, (GLsizei)s, 0, f->format, GL_UNSIGNED_BYTE,
                      k->img);
}

/* the least of TS_REPS uploads of f at s x s (to the return in ret, to
 * glFinish in fin), each into a new texture (fresh) or the same one */
static void ts_time(struct ts *k, const struct ts_fmt *f, unsigned s, int fresh, unsigned *ret, unsigned *fin)
{
    const struct gls_gl *g = &k->e->gl;
    GLuint name = 0;
    int r;
    *ret = *fin = ~0u;
    if (!fresh) {
        g->GenTextures(1, &name);
        g->BindTexture(GL_TEXTURE_2D, name);
        ts_image(k, f, 0, s);           /* the chain, before the timed ones */
    }
    for (r = 0; r < TS_REPS; r++) {
        unsigned long long t0, t1, t2;
        if (fresh) {
            g->GenTextures(1, &name);
            g->BindTexture(GL_TEXTURE_2D, name);
        }
        g->Finish();
        t0 = k->us(k->ctx);
        ts_image(k, f, 0, s);
        t1 = k->us(k->ctx);
        g->Finish();
        t2 = k->us(k->ctx);
        if (t1 - t0 < *ret) *ret = (unsigned)(t1 - t0);
        if (t2 - t0 < *fin) *fin = (unsigned)(t2 - t0);
        if (fresh) {
            g->BindTexture(GL_TEXTURE_2D, 0);
            g->DeleteTextures(1, &name);
        }
    }
    if (!fresh) {
        if (s == 1024u && f->bytes) {   /* rows that are no power of two */
            unsigned best = ~0u;
            for (r = 0; r < TS_REPS; r++) {
                unsigned long long t0, t1;
                g->Finish();
                t0 = k->us(k->ctx);
                g->TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 724, 724, f->format, GL_UNSIGNED_BYTE, k->img);
                g->Finish();
                t1 = k->us(k->ctx);
                if (t1 - t0 < best) best = (unsigned)(t1 - t0);
            }
            gls_info(k->e, "texspeed", "%s 724x724 into 1024x1024 (glTexSubImage2D): %u us, %u.%u MB/s", f->name, best,
                     ts_rate10(724u * 724u * f->bytes, best) / 10u, ts_rate10(724u * 724u * f->bytes, best) % 10u);
        }
        g->BindTexture(GL_TEXTURE_2D, 0);
        g->DeleteTextures(1, &name);
    }
}

void gls_texspeed(struct gls *e, const unsigned char *img, unsigned long long (*us)(void *ctx), void *ctx)
{
    static const unsigned sides[4] = { 256, 512, 1024, 2048 };
    const struct gls_gl *g = &e->gl;
    struct ts k;
    unsigned f, s, i;
    int s3tc;
    GLenum err;
    k.e = e;
    k.img = img;
    k.us = us;
    k.ctx = ctx;
    while (g->GetError() != GL_NO_ERROR) { }
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    {                                   /* the S3TC formats given? (gltest's dxtspeed asks so too) */
        GLuint name = 0;
        g->GenTextures(1, &name);
        g->BindTexture(GL_TEXTURE_2D, name);
        g->TexImage2D(GL_TEXTURE_2D, 0, 0x83f0, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
        s3tc = g->GetError() == GL_NO_ERROR && g->CompressedTexImage2D;
        g->BindTexture(GL_TEXTURE_2D, 0);
        g->DeleteTextures(1, &name);
        while (g->GetError() != GL_NO_ERROR) { }
    }
    for (f = 0; f < sizeof ts_fmts / sizeof ts_fmts[0]; f++) {
        const struct ts_fmt *t = &ts_fmts[f];
        if (t->s3tc && !s3tc) {
            gls_info(e, "texspeed", "%s: not offered", t->name);
            continue;
        }
        for (s = 0; s < 4; s++) {
            unsigned nret, nfin, aret, afin, n = ts_bytes(t, sides[s]);
            ts_time(&k, t, sides[s], 1, &nret, &nfin);
            ts_time(&k, t, sides[s], 0, &aret, &afin);
            gls_info(e, "texspeed",
                     "%s %ux%u: new %u us (%u to the return), again %u us (%u to the return), %u.%u MB/s again",
                     t->name, sides[s], sides[s], nfin, nret, afin, aret, ts_rate10(n, afin) / 10u,
                     ts_rate10(n, afin) % 10u);
        }
    }
    {                                   /* a game's load */
        static GLuint names[128];
        unsigned long long t0;
        unsigned took, l, n = 0;
        g->Finish();
        t0 = us(ctx);
        g->GenTextures(128, names);
        for (i = 0; i < 128; i++) {
            g->BindTexture(GL_TEXTURE_2D, names[i]);
            for (l = 0; l <= 8; l++) {
                g->TexImage2D(GL_TEXTURE_2D, (GLint)l, GL_RGBA8, (GLsizei)(256u >> l), (GLsizei)(256u >> l), 0, GL_RGBA,
                              GL_UNSIGNED_BYTE, img + i * 4096u);
                n += (256u >> l) * (256u >> l) * 4u;
            }
        }
        g->Finish();
        took = (unsigned)(us(ctx) - t0);
        g->BindTexture(GL_TEXTURE_2D, 0);
        g->DeleteTextures(128, names);
        gls_info(e, "texspeed", "load: 128 new 256x256 RGBA8 textures, nine levels each: %u us, %u us a texture, %u.%u MB/s",
                 took, took / 128u, ts_rate10(n, took) / 10u, ts_rate10(n, took) % 10u);
    }
    g->Finish();
    if ((err = g->GetError()) != GL_NO_ERROR) gls_info(e, "texspeed", "a GL error %x", err);
    while (g->GetError() != GL_NO_ERROR) { }
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
}
