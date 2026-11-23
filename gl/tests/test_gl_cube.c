/* SPDX-License-Identifier: MIT */
/* test_gl_cube.c - cube maps (GL_ARB_texture_cube_map; phase 8 step G21)
 * on the host:
 *   - nothing of it while caps.c does not report the extension (rule 1);
 *   - pending (GL_OPT_EXT_TEST, as gl-gpu runs it): the binding and its
 *     query, the target an object keeps, the six face targets of
 *     glTexImage2D and glTexSubImage2D, the errors (faces not square,
 *     beyond GL_CUBE_MAX, the cube target itself as an image target,
 *     proxies), glTexParameter of the cube target, the enable per unit
 *     and its precedence over GL_TEXTURE_2D, cube completeness;
 *   - the storage: one allocation of six chains in g3d_tex's cube layout,
 *     each face's texels where its level sits in its face (the fake's 2D
 *     blits carried out), the TIC entry of target CUBE, the sampler
 *     clamping every axis;
 *   - the keys and the sampling: a unit sampling its cube map is a cube
 *     stage with four coordinates; REFLECTION_MAP_ARB and NORMAL_MAP_ARB
 *     generation (s, t, r only); the vertex program in the interpreter
 *     against the extension's formulas, the pixel program sampling a cube
 *     of six colours, against the face the major axis picks (and, with
 *     2 x 2 faces, the texel the extension's (sc, tc, ma) table picks). */
#include "gltest.h"
#include "interp/interp.h"
#include "frontend/ffconst.h"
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

static void draw_point(void)
{
    G(Begin)(GL_POINTS);
    G(TexCoord3f)(1.0f, 0.2f, 0.1f);
    G(Vertex2f)(0.0f, 0.0f);
    G(End)();
    G(Flush)();
}

/* 2 x 2 RGBA faces: face f's texel (i, j) = (40 f + 20 i + 10 j + 5, 50 f, 255 - 30 f - 100 j - 50 i, 255) */
static u8 face_px[6][2 * 2 * 4];
static void face_init(void)
{
    u32 f, i, j;
    for (f = 0; f < 6; f++)
        for (j = 0; j < 2; j++)
            for (i = 0; i < 2; i++) {
                u8 *p = face_px[f] + (j * 2 + i) * 4;
                p[0] = (u8)(40 * f + 20 * i + 10 * j + 5);
                p[1] = (u8)(50 * f);
                p[2] = (u8)(255 - 30 * f - 100 * j - 50 * i);
                p[3] = 255;
            }
}

static void cube_faces(GLsizei size, u32 nface)
{
    static u8 big[64 * 64 * 4];
    u32 f, k;
    for (f = 0; f < nface; f++) {
        const u8 *px = face_px[f];
        if (size != 2) {                /* each face one colour: its texel (0, 0) */
            for (k = 0; k < (u32)(size * size); k++) memcpy(big + k * 4, face_px[f], 4);
            px = big;
        }
        G(TexImage2D)(GL_TEXTURE_CUBE_MAP_POSITIVE_X_ARB + f, 0, GL_RGBA, size, size, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    }
}

/* ------------------------------------------------------------ not reported */

static void cube_hidden(void)
{
    GLint iv[1] = { 7 };
    if (gl_caps_has_ext("GL_ARB_texture_cube_map")) {   /* reported (the row in exts[]): nothing hidden */
        G(GetIntegerv)(GL_TEXTURE_BINDING_CUBE_MAP_ARB, iv);
        CHECK(err() == GL_NO_ERROR && iv[0] == 0);
        return;
    }
    G(BindTexture)(GL_TEXTURE_CUBE_MAP_ARB, 3); CHECK(err() == GL_INVALID_ENUM);
    G(Enable)(GL_TEXTURE_CUBE_MAP_ARB); CHECK(err() == GL_INVALID_ENUM);
    G(GetIntegerv)(GL_TEXTURE_BINDING_CUBE_MAP_ARB, iv); CHECK(err() == GL_INVALID_ENUM && iv[0] == 7);
    G(GetIntegerv)(GL_MAX_CUBE_MAP_TEXTURE_SIZE_ARB, iv);
    CHECK(err() == (gl_caps_limit(GL_MAX_CUBE_MAP_TEXTURE_SIZE_ARB) ? GL_NO_ERROR : GL_INVALID_ENUM));
    G(TexImage2D)(GL_TEXTURE_CUBE_MAP_POSITIVE_X_ARB, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, face_px[0]);
    CHECK(err() == GL_INVALID_ENUM);
    G(TexGeni)(GL_S, GL_TEXTURE_GEN_MODE, GL_REFLECTION_MAP_ARB); CHECK(err() == GL_INVALID_ENUM);
    G(TexParameteri)(GL_TEXTURE_CUBE_MAP_ARB, GL_TEXTURE_MIN_FILTER, GL_NEAREST); CHECK(err() == GL_INVALID_ENUM);
    /* GL 1.2's GL_TEXTURE_WRAP_R comes with the cube maps only */
    G(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_R, GL_CLAMP); CHECK(err() == GL_INVALID_ENUM);
    G(GetTexParameteriv)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_R, iv); CHECK(err() == GL_INVALID_ENUM);
    CHECK(!gl_caps_has_ext("GL_ARB_texture_cube_map"));
}

/* ------------------------------------------------------------ the state */

static void cube_state(void)
{
    GLint iv[2];
    GLfloat fv[1];
    struct gl_texobj *t;
    G(GetIntegerv)(GL_TEXTURE_BINDING_CUBE_MAP_ARB, iv); CHECK(err() == GL_NO_ERROR && iv[0] == 0);
    G(GetIntegerv)(GL_MAX_CUBE_MAP_TEXTURE_SIZE_ARB, iv); CHECK(iv[0] == GL_CUBE_MAX);
    CHECK(!G(IsEnabled)(GL_TEXTURE_CUBE_MAP_ARB));
    G(BindTexture)(GL_TEXTURE_CUBE_MAP_ARB, 10);
    G(GetIntegerv)(GL_TEXTURE_BINDING_CUBE_MAP_ARB, iv); CHECK(iv[0] == 10);
    G(GetIntegerv)(GL_TEXTURE_BINDING_2D, iv); CHECK(iv[0] == 0);       /* a binding of its own */
    t = C->bound_cube[0];
    CHECK(t->name == 10 && t->target == GL_TEXTURE_CUBE_MAP_ARB && t->faces && G(IsTexture)(10));
    G(BindTexture)(GL_TEXTURE_2D, 10); CHECK(err() == GL_INVALID_OPERATION);   /* the target an object keeps */
    G(BindTexture)(GL_TEXTURE_2D, 11);
    G(BindTexture)(GL_TEXTURE_CUBE_MAP_ARB, 11); CHECK(err() == GL_INVALID_OPERATION);
    G(BindTexture)(GL_TEXTURE_2D, 0);
    /* unit 1 has its own */
    X(ActiveTextureARB)(GL_TEXTURE1_ARB);
    G(GetIntegerv)(GL_TEXTURE_BINDING_CUBE_MAP_ARB, iv); CHECK(iv[0] == 0);
    G(Enable)(GL_TEXTURE_CUBE_MAP_ARB);
    CHECK(G(IsEnabled)(GL_TEXTURE_CUBE_MAP_ARB));
    X(ActiveTextureARB)(GL_TEXTURE0_ARB);
    CHECK(!G(IsEnabled)(GL_TEXTURE_CUBE_MAP_ARB));
    X(ActiveTextureARB)(GL_TEXTURE1_ARB);
    G(Disable)(GL_TEXTURE_CUBE_MAP_ARB);
    X(ActiveTextureARB)(GL_TEXTURE0_ARB);
    CHECK(err() == GL_NO_ERROR);
    /* images: square faces at most GL_CUBE_MAX; the cube target is no image target */
    G(TexImage2D)(GL_TEXTURE_CUBE_MAP_NEGATIVE_Y_ARB, 0, GL_RGBA, 4, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    CHECK(err() == GL_INVALID_VALUE);
    G(TexImage2D)(GL_TEXTURE_CUBE_MAP_NEGATIVE_Y_ARB, 0, GL_RGBA, 2 * GL_CUBE_MAX, 2 * GL_CUBE_MAX, 0, GL_RGBA,
                  GL_UNSIGNED_BYTE, NULL);
    CHECK(err() == GL_INVALID_VALUE);
    G(TexImage2D)(GL_TEXTURE_CUBE_MAP_NEGATIVE_Y_ARB, 1, GL_RGBA, GL_CUBE_MAX, GL_CUBE_MAX, 0, GL_RGBA,
                  GL_UNSIGNED_BYTE, NULL);
    CHECK(err() == GL_INVALID_VALUE);   /* level 1 of a 2 GL_CUBE_MAX chain */
    G(TexImage2D)(GL_TEXTURE_CUBE_MAP_ARB, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    CHECK(err() == GL_INVALID_ENUM);
    /* the proxy (GL 1.3 3.8.1, docs/history/plans/gl13-plan.md WP6): a square
     * level up to GL_CUBE_MAX recorded, a larger one and one that is not
     * square zeroed, without an error (the faces' GL_INVALID_VALUE); its
     * levels apart from the 2D proxy's */
    G(TexImage2D)(GL_PROXY_TEXTURE_CUBE_MAP_ARB, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    CHECK(err() == GL_NO_ERROR);
    G(GetTexLevelParameteriv)(GL_PROXY_TEXTURE_CUBE_MAP_ARB, 0, GL_TEXTURE_WIDTH, iv);
    G(GetTexLevelParameteriv)(GL_PROXY_TEXTURE_CUBE_MAP_ARB, 0, GL_TEXTURE_HEIGHT, iv + 1);
    CHECK(err() == GL_NO_ERROR && iv[0] == 2 && iv[1] == 2 && C->proxy[3][0].w == 2 && C->proxy[1][0].w == 0);
    G(TexImage2D)(GL_PROXY_TEXTURE_CUBE_MAP_ARB, 1, GL_LUMINANCE, GL_CUBE_MAX / 2, GL_CUBE_MAX / 2, 0, GL_RGBA,
                  GL_UNSIGNED_BYTE, NULL);
    G(GetTexLevelParameteriv)(GL_PROXY_TEXTURE_CUBE_MAP_ARB, 1, GL_TEXTURE_WIDTH, iv);
    G(GetTexLevelParameteriv)(GL_PROXY_TEXTURE_CUBE_MAP_ARB, 1, GL_TEXTURE_LUMINANCE_SIZE, iv + 1);
    CHECK(err() == GL_NO_ERROR && iv[0] == GL_CUBE_MAX / 2 && iv[1] == 8);
    G(TexImage2D)(GL_PROXY_TEXTURE_CUBE_MAP_ARB, 1, GL_RGBA, GL_CUBE_MAX, GL_CUBE_MAX, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    G(GetTexLevelParameteriv)(GL_PROXY_TEXTURE_CUBE_MAP_ARB, 1, GL_TEXTURE_WIDTH, iv);
    G(GetTexLevelParameteriv)(GL_PROXY_TEXTURE_CUBE_MAP_ARB, 1, GL_TEXTURE_COMPONENTS, iv + 1);
    CHECK(err() == GL_NO_ERROR && iv[0] == 0 && iv[1] == 1);    /* beyond the level's largest: zeroed */
    G(TexImage2D)(GL_PROXY_TEXTURE_CUBE_MAP_ARB, 0, GL_RGBA, 4, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    CHECK(err() == GL_NO_ERROR);
    G(GetTexLevelParameteriv)(GL_PROXY_TEXTURE_CUBE_MAP_ARB, 0, GL_TEXTURE_WIDTH, iv);
    CHECK(iv[0] == 0 && C->proxy[3][0].w == 0);    /* not square: not supported */
    G(TexImage2D)(GL_PROXY_TEXTURE_CUBE_MAP_ARB, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    G(TexImage1D)(GL_PROXY_TEXTURE_CUBE_MAP_ARB, 0, GL_RGBA, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    CHECK(err() == GL_INVALID_ENUM);    /* a 2D target */
    G(TexSubImage2D)(GL_PROXY_TEXTURE_CUBE_MAP_ARB, 0, 0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, face_px[0]);
    CHECK(err() == GL_INVALID_ENUM);    /* no sub-image of a proxy */
    G(TexSubImage2D)(GL_TEXTURE_CUBE_MAP_POSITIVE_Z_ARB, 0, 0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, face_px[0]);
    CHECK(err() == GL_INVALID_OPERATION);   /* the face has no image yet */
    /* parameters of the cube target are the cube map's */
    G(TexParameteri)(GL_TEXTURE_CUBE_MAP_ARB, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    G(TexParameteri)(GL_TEXTURE_CUBE_MAP_ARB, GL_TEXTURE_WRAP_S, GL_CLAMP);
    G(GetTexParameteriv)(GL_TEXTURE_CUBE_MAP_ARB, GL_TEXTURE_MIN_FILTER, iv); CHECK(iv[0] == GL_NEAREST);
    /* GL_TEXTURE_WRAP_R (GL 1.2; Unreal Tournament 2003 sets it on its cube
     * maps): REPEAT at first, kept per object and answered, a value that
     * is no wrap mode refused; the 2D texture has its own */
    G(GetTexParameteriv)(GL_TEXTURE_CUBE_MAP_ARB, GL_TEXTURE_WRAP_R, iv); CHECK(iv[0] == GL_REPEAT && err() == GL_NO_ERROR);
    G(TexParameteri)(GL_TEXTURE_CUBE_MAP_ARB, GL_TEXTURE_WRAP_R, GL_CLAMP);
    G(GetTexParameteriv)(GL_TEXTURE_CUBE_MAP_ARB, GL_TEXTURE_WRAP_R, iv); CHECK(iv[0] == GL_CLAMP && err() == GL_NO_ERROR);
    G(GetTexParameteriv)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_R, iv); CHECK(iv[0] == GL_REPEAT && err() == GL_NO_ERROR);
    G(TexParameteri)(GL_TEXTURE_CUBE_MAP_ARB, GL_TEXTURE_WRAP_R, GL_LINEAR); CHECK(err() == GL_INVALID_ENUM);
    G(GetTexParameteriv)(GL_TEXTURE_CUBE_MAP_ARB, GL_TEXTURE_WRAP_R, iv); CHECK(iv[0] == GL_CLAMP);
    G(GetTexParameteriv)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, iv); CHECK(iv[0] == GL_NEAREST_MIPMAP_LINEAR);
    G(GetTexParameterfv)(GL_TEXTURE_CUBE_MAP_POSITIVE_X_ARB, GL_TEXTURE_MIN_FILTER, fv); CHECK(err() == GL_INVALID_ENUM);
    CHECK(t->min_filter == GL_NEAREST && t->wrap_s == GL_CLAMP);
    /* completeness: five faces are not a cube map, six are; a face of another size breaks it */
    cube_faces(2, 5);
    CHECK(err() == GL_NO_ERROR && !gl_tex_complete(t));
    cube_faces(2, 6);
    CHECK(err() == GL_NO_ERROR && gl_tex_complete(t));
    G(TexImage2D)(GL_TEXTURE_CUBE_MAP_POSITIVE_Y_ARB, 0, GL_LUMINANCE, 2, 2, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, face_px[2]);
    CHECK(!gl_tex_complete(t));         /* another storage */
    cube_faces(2, 6);
    CHECK(gl_tex_complete(t));
    G(TexParameteri)(GL_TEXTURE_CUBE_MAP_ARB, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
    CHECK(!gl_tex_complete(t));         /* the 1 x 1 levels missing */
    {
        u32 f;
        for (f = 0; f < 6; f++)
            G(TexImage2D)(GL_TEXTURE_CUBE_MAP_POSITIVE_X_ARB + f, 1, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, face_px[f]);
        CHECK(gl_tex_complete(t));
        G(TexImage2D)(GL_TEXTURE_CUBE_MAP_NEGATIVE_Z_ARB, 1, GL_RGBA, 0, 0, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        CHECK(!gl_tex_complete(t));
        G(TexImage2D)(GL_TEXTURE_CUBE_MAP_NEGATIVE_Z_ARB, 1, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, face_px[5]);
        CHECK(gl_tex_complete(t));
    }
    G(TexParameteri)(GL_TEXTURE_CUBE_MAP_ARB, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    /* deleting a bound cube map binds the default cube map */
    G(BindTexture)(GL_TEXTURE_CUBE_MAP_ARB, 12);
    {
        GLuint n = 12;
        G(DeleteTextures)(1, &n);
    }
    G(GetIntegerv)(GL_TEXTURE_BINDING_CUBE_MAP_ARB, iv); CHECK(iv[0] == 0 && C->bound_cube[0] == C->def_cube);
    G(BindTexture)(GL_TEXTURE_CUBE_MAP_ARB, 10);
    CHECK(err() == GL_NO_ERROR);
}

/* ------------------------------------------------------------ the storage and the entries */

static const u32 *tic_words(u32 i) { return (const u32 *)((u8 *)fake_cpu(&F, gl_scr.txc.gpu) + i * 32); }
static const u32 *tsc_words(u32 i) { return (const u32 *)((u8 *)fake_cpu(&F, gl_scr.txc.gpu) + G3D_TSC_OFF + i * 32); }

static void cube_storage(void)
{
    struct gl_texobj *t = C->bound_cube[0];
    const struct g3d_tex_fmt *f = gl_tex_fmt(GL_TH_RGBA8);
    struct g3d_tic d;
    struct g3d_sampler s;
    struct g3d_tex_level l0;
    u32 e[8], k[8], fc, i, j, bind, tsc;
    u8 *base;
    CHECK(t->name == 10 && t->bo.handle && t->w0 == 2 && t->nlvl == 2);
    CHECK(t->face_stride == g3d_tex_face_stride(f, 2, 2, 2) && t->bo.size >= g3d_tex_size(f, 2, 2, 2, 6));
    G(Enable)(GL_TEXTURE_CUBE_MAP_ARB);
    fake_log_reset(&F);
    draw_point();                       /* the uploads are blitted at the kick */
    CHECK(err() == GL_NO_ERROR && C->unit_on[0] && C->unit_cube[0] && C->unit_obj[0] == t);
    base = (u8 *)fake_cpu(&F, t->bo.gpu);
    for (fc = 0; fc < 6 && base; fc++) {
        struct g3d_tex_level lv;
        u32 off = g3d_tex_level(f, 2, 2, 0, &lv) + fc * t->face_stride;
        for (j = 0; j < 2; j++)
            for (i = 0; i < 2; i++) {
                const u8 *p = base + off + fake_surf_off(lv.pitch, f->bpb, lv.tile_mode, i, j);
                CHECKF(!memcmp(p, face_px[fc] + (j * 2 + i) * 4, 4), "face %u texel (%u, %u): %02x%02x%02x", fc, i, j, p[0],
                       p[1], p[2]);
            }
        off = g3d_tex_level(f, 2, 2, 1, &lv) + fc * t->face_stride;
        CHECKF(!memcmp(base + off, face_px[fc], 4), "face %u level 1", fc);
    }
    /* the TIC entry: CUBE, level 0 at the allocation */
    g3d_tex_level(f, 2, 2, 0, &l0);
    memset(&d, 0, sizeof d);
    d.tic0 = f->tic0;
    d.addr = t->bo.gpu;
    d.target = G3D_TEX_CUBE;
    d.tile_mode = l0.tile_mode;
    d.width = d.height = 2;
    d.levels = 2;
    g3d_tic_entry(e, &d);
    bind = fake_nth(&F, S3, NV50_3D_BIND_TIC(2), 0);
    CHECK(bind != ~0u && (bind >> 9) == (u32)t->tic && !memcmp(tic_words((u32)t->tic), e, 32));
    /* the sampler: nearest, every axis clamped to the edge (G3D_SAMPLER_CUBE) */
    memset(&s, 0, sizeof s);
    s.wrap_u = G3D_WRAP_EDGE;
    s.wrap_v = G3D_WRAP_REPEAT;
    s.wrap_p = G3D_WRAP_REPEAT;
    s.mag = G3D_FILTER_LINEAR;
    s.min = G3D_FILTER_NEAREST;
    s.mip = G3D_MIP_NONE;
    s.max_lod = 15.0f;
    s.flags = G3D_SAMPLER_CUBE;
    g3d_tsc_entry(k, &s);
    tsc = fake_nth(&F, S3, NV50_3D_BIND_TSC(2), 0) >> 12;
    CHECK(!memcmp(tsc_words(tsc), k, 32));
    /* the program: stage 0 samples a cube by four coordinates */
    {
        const struct ffps_key *pk = (const struct ffps_key *)gl_scr.fp->key;
        const struct ffvs_key *vk = (const struct ffvs_key *)gl_scr.vp->key;
        CHECK(pk->st[0].tex == IR_TEX_CUBE && !pk->st[0].proj && vk->tc_dims[0] == 4);
    }
    /* a sub-image of a face goes to that face */
    {
        static const u8 red[4] = { 255, 0, 0, 255 };
        struct g3d_tex_level lv;
        u32 off = g3d_tex_level(f, 2, 2, 0, &lv) + 3 * t->face_stride;
        G(TexSubImage2D)(GL_TEXTURE_CUBE_MAP_NEGATIVE_Y_ARB, 0, 1, 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, red);
        draw_point();
        CHECK(base && !memcmp(base + off + fake_surf_off(lv.pitch, f->bpb, lv.tile_mode, 1, 1), red, 4));
        CHECK(base && !memcmp(base + off + fake_surf_off(lv.pitch, f->bpb, lv.tile_mode, 0, 1), face_px[3] + 8, 4));
        G(TexSubImage2D)(GL_TEXTURE_CUBE_MAP_NEGATIVE_Y_ARB, 0, 1, 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, face_px[3] + 12);
    }
    /* the cube map's enable wins over 2D; an incomplete cube map is the unit off */
    G(Enable)(GL_TEXTURE_2D);
    draw_point();
    CHECK(C->unit_cube[0] && C->unit_obj[0] == t);
    G(TexImage2D)(GL_TEXTURE_CUBE_MAP_NEGATIVE_X_ARB, 0, GL_RGBA, 0, 0, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    draw_point();
    CHECK(!C->unit_on[0] && !C->unit_cube[0] && !C->unit_obj[0]);
    cube_faces(2, 6);
    G(Disable)(GL_TEXTURE_2D);
    G(Disable)(GL_TEXTURE_CUBE_MAP_ARB);
    draw_point();
    CHECK(!C->unit_on[0] && F.bad_blits == 0 && err() == GL_NO_ERROR);
}

/* ------------------------------------------------------------ generation and sampling */

/* the face and texel GL picks for direction r (ARB_texture_cube_map
 * 3.8.6's table: major axis, sc, tc; s = (sc/|ma| + 1)/2), 2 x 2 faces */
static void ref_cube(const double *r, u32 *face, u32 *ti, u32 *tj, double *margin)
{
    double ax = fabs(r[0]), ay = fabs(r[1]), az = fabs(r[2]), sc, tc, ma, s, t;
    if (ax >= ay && ax >= az) {
        ma = ax; *face = r[0] > 0 ? 0 : 1;
        sc = r[0] > 0 ? -r[2] : r[2];
        tc = -r[1];
    } else if (ay >= az) {
        ma = ay; *face = r[1] > 0 ? 2 : 3;
        sc = r[0];
        tc = r[1] > 0 ? r[2] : -r[2];
    } else {
        ma = az; *face = r[2] > 0 ? 4 : 5;
        sc = r[2] > 0 ? r[0] : -r[0];
        tc = -r[1];
    }
    s = (sc / ma + 1) / 2;
    t = (tc / ma + 1) / 2;
    *ti = s < 0.5 ? 0 : 1;
    *tj = t < 0.5 ? 0 : 1;
    {   /* how near a face or texel boundary: a tie of axes, s or t at 0.5 */
        double m1 = ax > ay ? ax : ay, m2;
        double hi = ax > ay ? (ax > az ? ax : az) : (ay > az ? ay : az);
        m2 = hi == ax ? (ay > az ? ay : az) : hi == ay ? (ax > az ? ax : az) : m1;
        *margin = hi - m2;
        if (fabs(s - 0.5) < *margin) *margin = fabs(s - 0.5);
        if (fabs(t - 0.5) < *margin) *margin = fabs(t - 0.5);
    }
}

static u32 nsamples, rng = 4242;
static double rnd(double lo, double hi)
{
    rng = rng * 1103515245u + 12345u;
    return lo + (hi - lo) * (double)((rng >> 8) & 0xffff) / 65535.0;
}

static void unit3(double *v)
{
    double l = sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l > 0) { v[0] /= l; v[1] /= l; v[2] /= l; }
}

/* mode: GL_REFLECTION_MAP_ARB, GL_NORMAL_MAP_ARB, or 0: (s, t, r) given */
static void cube_sample(GLenum mode, int rotate)
{
    struct ffvs_key vk;
    struct ffps_key pk;
    struct sh_ir_module vs, ps;
    struct sh_diag d;
    struct sh_texture tx;
    static GLfloat vc[256][4], pc[16][4];
    static float texels[6 * 4 * 4];
    double mv[16];
    GLfloat mf[16];
    u32 f, i, k, v, bad = 0, judged = 0;
    for (f = 0; f < 6; f++)
        for (i = 0; i < 4; i++)
            for (k = 0; k < 4; k++) texels[(f * 4 + i) * 4 + k] = face_px[f][i * 4 + k] / 255.0f;
    memset(&tx, 0, sizeof tx);
    tx.target = IR_TEX_CUBE;
    tx.width = tx.height = 2;
    tx.depth = 1;
    tx.texels = texels;
    tx.filter = SH_FILTER_POINT;
    tx.address[0] = tx.address[1] = tx.address[2] = SH_ADDR_CLAMP;
    for (i = 0; i < 16; i++) mv[i] = (i % 5) == 0;
    if (rotate) { mv[0] = 0.6; mv[2] = -0.8; mv[8] = 0.8; mv[10] = 0.6; mv[12] = 0.5; mv[14] = -1.0; }
    for (i = 0; i < 16; i++) mf[i] = (GLfloat)mv[i];
    G(MatrixMode)(GL_MODELVIEW);
    G(LoadMatrixf)(mf);
    G(Enable)(GL_TEXTURE_CUBE_MAP_ARB);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    if (mode) {
        G(TexGeni)(GL_S, GL_TEXTURE_GEN_MODE, (GLint)mode);
        G(TexGeni)(GL_T, GL_TEXTURE_GEN_MODE, (GLint)mode);
        G(TexGeni)(GL_R, GL_TEXTURE_GEN_MODE, (GLint)mode);
        G(Enable)(GL_TEXTURE_GEN_S);
        G(Enable)(GL_TEXTURE_GEN_T);
        G(Enable)(GL_TEXTURE_GEN_R);
    }
    draw_point();                       /* gl_tex_validate: the unit samples its cube map */
    gl_ffmap_src(C, 0);
    gl_ffmap_keys(C, &vk, &pk);
    CHECK(pk.st[0].tex == IR_TEX_CUBE && vk.tc_dims[0] == 4);
    if (mode) {
        u8 m = mode == GL_REFLECTION_MAP_ARB ? FFVS_GLGEN_REFLECTION : FFVS_GLGEN_NORMAL;
        CHECK(vk.tc_glgen[0][0] == m && vk.tc_glgen[0][1] == m && vk.tc_glgen[0][2] == m && !vk.tc_glgen[0][3] && vk.normal);
    }
    if (sh_build_ffvs(&vk, &vs, &d) != SH_OK || sh_build_ffps(&pk, &ps, &d) != SH_OK) {
        CHECKF(0, "cube programs: %s", d.msg);
        return;
    }
    gl_ffmap_vs_constants(C, vc, 256);
    gl_ffmap_ps_constants(C, pc, 16);
    for (v = 0; v < 64; v++) {
        struct sh_interp_io io;
        double p[3], n[3], tc[3], E[3], N[3], dir[3], margin, dt;
        u32 face, ti, tj;
        s32 o, oc;
        float out[4];
        p[0] = rnd(-2, 2); p[1] = rnd(-2, 2); p[2] = rnd(-6, -1);
        n[0] = rnd(-1, 1); n[1] = rnd(-1, 1); n[2] = rnd(-1, 1);
        unit3(n);
        tc[0] = rnd(-1, 1); tc[1] = rnd(-1, 1); tc[2] = rnd(-1, 1);
        for (i = 0; i < 3; i++) E[i] = mv[i] * p[0] + mv[4 + i] * p[1] + mv[8 + i] * p[2] + mv[12 + i];
        for (i = 0; i < 3; i++) N[i] = mv[i] * n[0] + mv[4 + i] * n[1] + mv[8 + i] * n[2];   /* a rotation */
        if (mode == GL_NORMAL_MAP_ARB) {
            memcpy(dir, N, sizeof dir);
        } else if (mode == GL_REFLECTION_MAP_ARB) {
            unit3(E);                   /* u, the unit vector from the eye to the vertex */
            dt = N[0] * E[0] + N[1] * E[1] + N[2] * E[2];
            for (i = 0; i < 3; i++) dir[i] = E[i] - 2 * dt * N[i];
        } else {
            memcpy(dir, tc, sizeof dir);
        }
        ref_cube(dir, &face, &ti, &tj, &margin);
        sh_interp_io_init(&io);
        io.fconst = (const float (*)[4])vc;
        io.nfconst = 256;
        for (i = 0; i < vs.ninput; i++) {
            float *x = io.inputs[i];
            x[3] = 1;
            switch (vs.inputs[i].usage) {
            case IR_SEM_POSITION: x[0] = (float)p[0]; x[1] = (float)p[1]; x[2] = (float)p[2]; break;
            case IR_SEM_NORMAL: x[0] = (float)n[0]; x[1] = (float)n[1]; x[2] = (float)n[2]; break;
            case IR_SEM_TEXCOORD: x[0] = (float)tc[0]; x[1] = (float)tc[1]; x[2] = (float)tc[2]; break;
            default: x[0] = x[1] = x[2] = 1; break;
            }
        }
        if (sh_interp_run(&vs, &io, &d) != SH_OK || (o = ir_find_output(&vs, IR_SEM_TEXCOORD, 0)) < 0) {
            bad++;
            continue;
        }
        for (i = 0; i < 3; i++)
            if (fabs(io.outputs[o][i] - dir[i]) > 1e-4) {
                if (bad++ < 3)
                    fprintf(stderr, "  cube 0x%x: vertex %u coordinate %u is %.5f, GL says %.5f\n", mode, v, i,
                            (double)io.outputs[o][i], dir[i]);
                break;
            }
        memcpy(out, io.outputs[o], 16);
        if (margin < 1e-3) continue;
        sh_interp_io_init(&io);
        io.fconst = (const float (*)[4])pc;
        io.nfconst = 16;
        io.tex[0] = &tx;
        for (i = 0; i < ps.ninput; i++) {
            if (ps.inputs[i].usage == IR_SEM_TEXCOORD) memcpy(io.inputs[i], out, 16);
            if (ps.inputs[i].usage == IR_SEM_COLOR) io.inputs[i][0] = io.inputs[i][1] = io.inputs[i][2] = io.inputs[i][3] = 1;
        }
        if (sh_interp_run(&ps, &io, &d) != SH_OK || (oc = ir_find_output(&ps, IR_SEM_COLOR, 0)) < 0) {
            bad++;
            continue;
        }
        judged++;
        {
            const u8 *want = face_px[face] + (tj * 2 + ti) * 4;
            if (fabs(io.outputs[oc][0] * 255 - want[0]) > 0.5 || fabs(io.outputs[oc][1] * 255 - want[1]) > 0.5 ||
                fabs(io.outputs[oc][2] * 255 - want[2]) > 0.5) {
                if (bad++ < 3)
                    fprintf(stderr, "  cube 0x%x: (%.3f %.3f %.3f) sampled (%.0f %.0f %.0f), GL: face %u texel (%u, %u)\n",
                            mode, dir[0], dir[1], dir[2], io.outputs[oc][0] * 255, io.outputs[oc][1] * 255,
                            io.outputs[oc][2] * 255, face, ti, tj);
            }
        }
    }
    CHECKF(bad == 0 && judged > 40, "cube 0x%x, rotated %d: %u wrong of %u judged", mode, rotate, bad, judged);
    nsamples += judged;
    ir_module_fini(&vs);
    ir_module_fini(&ps);
    G(Disable)(GL_TEXTURE_GEN_S);
    G(Disable)(GL_TEXTURE_GEN_T);
    G(Disable)(GL_TEXTURE_GEN_R);
    G(Disable)(GL_TEXTURE_CUBE_MAP_ARB);
    G(TexEnvi)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    G(LoadIdentity)();
    CHECK(err() == GL_NO_ERROR);
}

static void cube_texgen_state(void)
{
    GLint iv[1];
    G(TexGeni)(GL_R, GL_TEXTURE_GEN_MODE, GL_REFLECTION_MAP_ARB);
    G(TexGeni)(GL_T, GL_TEXTURE_GEN_MODE, GL_NORMAL_MAP_ARB);
    CHECK(err() == GL_NO_ERROR);
    G(GetTexGeniv)(GL_R, GL_TEXTURE_GEN_MODE, iv); CHECK(iv[0] == GL_REFLECTION_MAP_ARB);
    G(GetTexGeniv)(GL_T, GL_TEXTURE_GEN_MODE, iv); CHECK(iv[0] == GL_NORMAL_MAP_ARB);
    G(TexGeni)(GL_Q, GL_TEXTURE_GEN_MODE, GL_REFLECTION_MAP_ARB); CHECK(err() == GL_INVALID_ENUM);
    G(TexGeni)(GL_Q, GL_TEXTURE_GEN_MODE, GL_NORMAL_MAP_ARB); CHECK(err() == GL_INVALID_ENUM);
    G(TexGeni)(GL_R, GL_TEXTURE_GEN_MODE, GL_EYE_LINEAR);
    G(TexGeni)(GL_T, GL_TEXTURE_GEN_MODE, GL_EYE_LINEAR);
}

int main(void)
{
    face_init();
    setup_opts = 0;
    CHECK(setup(32, 32, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    cube_hidden();
    CHECK(F.bad_headers == 0);
    teardown();
    setup_opts = GL_OPT_EXT_TEST;       /* the pending row, as gl-gpu runs it */
    CHECK(setup(32, 32, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    cube_state();
    cube_storage();
    cube_texgen_state();
    cube_sample(0, 0);
    cube_sample(GL_NORMAL_MAP_ARB, 0);
    cube_sample(GL_NORMAL_MAP_ARB, 1);
    cube_sample(GL_REFLECTION_MAP_ARB, 0);
    cube_sample(GL_REFLECTION_MAP_ARB, 1);
    CHECK(F.bad_headers == 0);
    teardown();
    printf("test_gl_cube: %u cube samples against ARB_texture_cube_map's faces and texels\n", nsamples);
    return done("test_gl_cube");
}
