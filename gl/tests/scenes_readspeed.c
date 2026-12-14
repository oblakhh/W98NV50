/* SPDX-License-Identifier: MIT */
/*
 * scenes_readspeed.c - the speed of read-backs through the GL API, the
 * same code on the card from Linux (`build/gl-gpu readspeed`) and in the
 * guest (`gltest readspeed`). Not a scene: nothing is drawn or judged, and
 * gls_run does not run it; info lines only ("info readspeed: ...").
 *
 * The drawable is at least 512 x 512 (the window of Paul's Projects'
 * shadow-map demo, docs/software.md). Each time is the least of three, from
 * a glFinish to the call's return (glReadPixels and glGetTexImage wait for
 * their data) or to a glFinish after it (the copies):
 * - glReadPixels of 64 x 64, 256 x 256 and 512 x 512: the depths as
 *   GL_UNSIGNED_BYTE, GL_UNSIGNED_SHORT and GL_FLOAT, the colours as
 *   GL_RGBA bytes, the stencil indices as bytes;
 * - glCopyTexSubImage2D of 256 x 256 into GL_RGBA8 (the blit path from a
 *   32-bpp drawable), GL_ALPHA8 and GL_LUMINANCE8 (the read-back path);
 * - glGetTexImage of a 256 x 256 GL_RGBA8 level;
 * - the shadow-map demo's 8-bit step, once a frame there: a depth clear,
 *   glReadPixels of 256 x 256 depths as bytes and glTexSubImage2D of them
 *   into a GL_ALPHA8 texture, to glFinish.
 *
 * MB/s are of the client's bytes (the texels' for the copies).
 */
#include "scenes_int.h"

#define RS_REPS 3

struct rs {
    struct gls *e;
    unsigned char *buf;                 /* 512 x 512 x 4 bytes */
    unsigned long long (*us)(void *ctx);
    void *ctx;
};

/* MB/s of n bytes in us microseconds, in tenths */
static unsigned rs_rate10(unsigned n, unsigned us)
{
    return us ? (unsigned)((unsigned long long)n * 10u / us) : 0u;
}

/* the least of RS_REPS glReadPixels of s x s (format, type) */
static unsigned rs_read(struct rs *k, unsigned s, GLenum format, GLenum type)
{
    const struct gls_gl *g = &k->e->gl;
    unsigned best = ~0u;
    int r;
    for (r = 0; r < RS_REPS; r++) {
        unsigned long long t0;
        g->Finish();
        t0 = k->us(k->ctx);
        g->ReadPixels(0, 0, (GLsizei)s, (GLsizei)s, format, type, k->buf);
        t0 = k->us(k->ctx) - t0;
        if (t0 < best) best = (unsigned)t0;
    }
    return best;
}

/* a new s x s texture of `internal` with GL_NEAREST filters (no chain), bound */
static GLuint rs_tex(struct rs *k, GLint internal, GLenum format, unsigned s)
{
    const struct gls_gl *g = &k->e->gl;
    GLuint name = 0;
    g->GenTextures(1, &name);
    g->BindTexture(GL_TEXTURE_2D, name);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    g->TexImage2D(GL_TEXTURE_2D, 0, internal, (GLsizei)s, (GLsizei)s, 0, format, GL_UNSIGNED_BYTE, k->buf);
    return name;
}

static void rs_untex(struct rs *k, GLuint name)
{
    const struct gls_gl *g = &k->e->gl;
    g->BindTexture(GL_TEXTURE_2D, 0);
    g->DeleteTextures(1, &name);
}

/* the least of RS_REPS glCopyTexSubImage2D of s x s into a texture of `internal`, to glFinish */
static unsigned rs_copy(struct rs *k, GLint internal, GLenum format, unsigned s)
{
    const struct gls_gl *g = &k->e->gl;
    GLuint name = rs_tex(k, internal, format, s);
    unsigned best = ~0u;
    int r;
    for (r = 0; r < RS_REPS; r++) {
        unsigned long long t0;
        g->Finish();
        t0 = k->us(k->ctx);
        g->CopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, (GLsizei)s, (GLsizei)s);
        g->Finish();
        t0 = k->us(k->ctx) - t0;
        if (t0 < best) best = (unsigned)t0;
    }
    rs_untex(k, name);
    return best;
}

void gls_readspeed(struct gls *e, unsigned char *buf, unsigned long long (*us)(void *ctx), void *ctx)
{
    static const unsigned sides[3] = { 64, 256, 512 };
    static const struct {
        const char *name;
        GLenum format, type;
        unsigned bytes;
    } reads[5] = {
        { "depth as GL_UNSIGNED_BYTE", GL_DEPTH_COMPONENT, GL_UNSIGNED_BYTE, 1 },
        { "depth as GL_UNSIGNED_SHORT", GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT, 2 },
        { "depth as GL_FLOAT", GL_DEPTH_COMPONENT, GL_FLOAT, 4 },
        { "colour as GL_RGBA bytes", GL_RGBA, GL_UNSIGNED_BYTE, 4 },
        { "stencil as GL_UNSIGNED_BYTE", GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, 1 },
    };
    static const struct {
        const char *name;
        GLint internal;
        GLenum format;
    } copies[3] = {
        { "GL_RGBA8", GL_RGBA8, GL_RGBA },
        { "GL_ALPHA8", GL_ALPHA8, GL_ALPHA },
        { "GL_LUMINANCE8", GL_LUMINANCE8, GL_LUMINANCE },
    };
    const struct gls_gl *g = &e->gl;
    struct rs k;
    unsigned i, s, t;
    GLenum err;
    k.e = e;
    k.buf = buf;
    k.us = us;
    k.ctx = ctx;
    if (e->w < 512 || e->h < 512) {
        gls_info(e, "readspeed", "the drawable is %dx%d: 512x512 needed", e->w, e->h);
        return;
    }
    while (g->GetError() != GL_NO_ERROR) { }
    g->PixelStorei(GL_PACK_ALIGNMENT, 1);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    g->ClearColor(0.25f, 0.5f, 0.75f, 1.0f);
    g->ClearDepth(0.5);
    g->ClearStencil(0x5a);
    g->Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    for (i = 0; i < sizeof reads / sizeof reads[0]; i++)
        for (s = 0; s < 3; s++) {
            unsigned n = sides[s] * sides[s] * reads[i].bytes;
            t = rs_read(&k, sides[s], reads[i].format, reads[i].type);
            gls_info(e, "readspeed", "glReadPixels %ux%u %s: %u us, %u.%u MB/s", sides[s], sides[s], reads[i].name, t,
                     rs_rate10(n, t) / 10u, rs_rate10(n, t) % 10u);
        }
    for (i = 0; i < sizeof copies / sizeof copies[0]; i++) {
        t = rs_copy(&k, copies[i].internal, copies[i].format, 256);
        gls_info(e, "readspeed", "glCopyTexSubImage2D 256x256 into %s: %u us (to glFinish)", copies[i].name, t);
    }
    {                                   /* glGetTexImage */
        GLuint name = rs_tex(&k, GL_RGBA8, GL_RGBA, 256);
        unsigned best = ~0u;
        int r;
        for (r = 0; r < RS_REPS; r++) {
            unsigned long long t0;
            g->Finish();
            t0 = us(ctx);
            g->GetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, buf);
            t0 = us(ctx) - t0;
            if (t0 < best) best = (unsigned)t0;
        }
        rs_untex(&k, name);
        gls_info(e, "readspeed", "glGetTexImage 256x256 GL_RGBA8 as GL_RGBA bytes: %u us, %u.%u MB/s", best,
                 rs_rate10(256u * 256u * 4u, best) / 10u, rs_rate10(256u * 256u * 4u, best) % 10u);
    }
    {                                   /* the shadow-map demo's 8-bit step */
        GLuint name = rs_tex(&k, GL_ALPHA8, GL_ALPHA, 256);
        unsigned best = ~0u;
        int r;
        for (r = 0; r < RS_REPS; r++) {
            unsigned long long t0;
            g->Finish();
            t0 = us(ctx);
            g->Clear(GL_DEPTH_BUFFER_BIT);
            g->ReadPixels(0, 0, 256, 256, GL_DEPTH_COMPONENT, GL_UNSIGNED_BYTE, buf);
            g->TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 256, 256, GL_ALPHA, GL_UNSIGNED_BYTE, buf);
            g->Finish();
            t0 = us(ctx) - t0;
            if (t0 < best) best = (unsigned)t0;
        }
        rs_untex(&k, name);
        gls_info(e, "readspeed",
                 "the shadow-map demo's 8-bit step (depth clear, 256x256 depths as bytes, glTexSubImage2D into "
                 "GL_ALPHA8): %u us (to glFinish)", best);
    }
    g->Finish();
    if ((err = g->GetError()) != GL_NO_ERROR) gls_info(e, "readspeed", "a GL error %x", err);
    while (g->GetError() != GL_NO_ERROR) { }
    g->PixelStorei(GL_PACK_ALIGNMENT, 4);
    g->PixelStorei(GL_UNPACK_ALIGNMENT, 4);
}
