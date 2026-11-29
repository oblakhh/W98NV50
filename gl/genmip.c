/* SPDX-License-Identifier: MIT */
/*
 * genmip.c - GL 1.4's automatic mipmap generation (3.8.4, 3.8.8, 5.6,
 * appendix G.1; GL_SGIS_generate_mipmap; docs/history/plans/gl14-plan.md WP6,
 * D12): the levels below the base level of a texture whose
 * GL_GENERATE_MIPMAP is on, after every image command that changed the
 * base level (tex.c gl_tex_image and gl_tex_subimage: glTexImage1D/2D/3D,
 * glTexSubImage1D/2D/3D; teximage.c: glCopyTexImage1D/2D,
 * glCopyTexSubImage1D/2D/3D; texcomp.c: glCompressedTexImage2D,
 * glCompressedTexSubImage2D). The contract is tex_int.h's.
 *
 * Which levels (3.8.8, Mesa's check_gen_mipmap and _mesa_compute_num_levels):
 * the command's level is the base level and below the maximum level; then
 * levels base + 1 .. q, q = min(p, GL_TEXTURE_MAX_LEVEL), p the base level
 * plus log2 of its largest size (a 1D level's height and a 2D level's
 * depth are 1), each defined with the base level's internal format,
 * border and storage, its size halved (at least 1) per level, and in the
 * chain wherever the base level is (the chain holds every level the size
 * of level 0 implies, tex.c). A cube map's face changed is the only face
 * generated. A proxy target has no object and never generates. A level
 * the chain does not hold (a base level that does not fit level 0's
 * chain) generates nothing (tex.c logs such a level once a texture).
 *
 * How (D12):
 * - the 2D engine (gpu_chain): level l + 1 from level l by one bilinear
 *   blit, FILTER_BILINEAR | ORIGIN_CORNER, DU and DV 2 (1 along a
 *   dimension already 1), the source origin half a step in, on the
 *   level's own block-linear surface (RGBA8_UNORM, RGBX8_UNORM, R8_UNORM
 *   for luminance, alpha and intensity, R32_FLOAT for GL 1.4's depth
 *   textures), after GRAPH_SERIALIZE (the draws queued before read the old
 *   levels), in order with everything else on the channel: no wait. Each
 *   texel is within half a step of the 2 x 2 (2 x 1) box mean, a depth
 *   within 2.98e-8 of it (H8: docs/hw/2d.md "Stretched blits"; gl-gpu
 *   ggenmip, card B, 2026-11-27);
 * - the CPU (cpu_chain) for 3D textures (2 x 2 x 2), luminance-alpha (the
 *   2D engine refuses RG8_UNORM, H8) and the S3TC storages: the base
 *   level as the command's client image (src) or read back from the chain
 *   (gl_tex_get_rows: a GPU wait), the S3TC blocks decoded by the card's
 *   rule (dxtc.c; glCompressedTexImage2D's blocks from the client's
 *   memory), each level the rounded box mean of the one before in
 *   process memory (a byte of a texel at a time: every colour storage's
 *   components are bytes; a depth texel's float the mean in doubles
 *   rounded to a float, under gl_genmip_path 1), uploaded as the image
 *   commands upload (S3TC levels encoded again, texcomp.c gl_tc_put_rgba).
 * GL_GENERATE_MIPMAP_HINT is kept and answered (state.c, get.c) and chooses
 * nothing (D12): both paths are 2 x 2 box filters, 3.8.8's recommendation.
 *
 * A context counts the chains it generated on each path and the CPU's time
 * and logs them at its end (context.c); the first CPU chain from a base
 * level of 64 K texels or more is logged with its time.
 */
#include "tex_int.h"
#include "dxtc.h"
#include "pb_nv50.h"
#include "hw/nv50_2d.h"
#include "hw/nv50_3d.h"
#include "hw/nv50_defs.h"
#include "nv50_classes.h"

#define S3D NV50_SUBCH_3D

u32 gl_genmip_path;                     /* tex_int.h: 0 the 2D engine where it applies, 1 the CPU (host tests) */

static u32 mini(u32 v, u32 k) { return v >> k ? v >> k : 1u; }

int gl_tex_genmip_on(const struct gl_texobj *t, u32 level)
{
    return t && t->gen_mipmap && (GLint)level == t->base_level && t->base_level < t->max_level;
}

/* the 2D engine's surface format the reduction of storage th takes (H8),
 * 0: the CPU's */
static u32 gpu_format(const struct gl_texobj *t, u32 th)
{
    if (gl_genmip_path == 1 || t->target == GL_TEXTURE_3D) return 0;
    switch (th) {
    case GL_TH_RGBA8: return NV_G80_SURFACE_FORMAT_RGBA8_UNORM;
    case GL_TH_RGBX8: return NV_G80_SURFACE_FORMAT_RGBX8_UNORM;    /* its X byte written 0, never read (TIC alpha ONE) */
    case GL_TH_L8: case GL_TH_A8: case GL_TH_I8: return NV_G80_SURFACE_FORMAT_R8_UNORM;
    case GL_TH_Z32F: return NV_G80_SURFACE_FORMAT_R32_FLOAT;      /* GL 1.4's depth textures (H8) */
    }
    return 0;                           /* LA8 (RG8_UNORM refused), the S3TC storages */
}

int gl_tex_genmip_cpu(const struct gl_texobj *t, u32 th)
{
    return !gpu_format(t, th);
}

/* ------------------------------------------------------------ the 2D engine */

static void gpu_chain(struct gl_texobj *t, u32 fc, u32 base, u32 q, u32 fmt)
{
    struct pb *p = gl_scr.pb;
    u32 l;
    pb_space(p, 2);
    pb_method1(p, S3D, NV50_3D_GRAPH_SERIALIZE, 0);    /* queued draws read the old levels; the upload has landed */
    for (l = base; l < q; l++) {
        struct g3d_tex_level s, d;
        u32 so = gl_tex_level_of(t, fc, l, &s), dof = gl_tex_level_of(t, fc, l + 1, &d);
        u32 du = s.bx / d.bx, dv = s.by / d.by;
        /* half a step into the source: 1 at a step of 2, 1/2 at a step of 1 */
        pb_space(p, 2 * PB_NV50_2D_SURFACE_WORDS + PB_NV50_2D_BLIT_CTL_WORDS);
        pb_nv50_2d_surface_tiled(p, 0, t->bo.gpu + dof, d.tile_mode, d.bx, d.by, fmt);
        pb_nv50_2d_surface_tiled(p, 1, t->bo.gpu + so, s.tile_mode, s.bx, s.by, fmt);
        pb_nv50_2d_blit_ctl(p, NV50_2D_BLIT_CONTROL_FILTER_BILINEAR | NV50_2D_BLIT_CONTROL_ORIGIN_CORNER, 0, 0, d.bx,
                            d.by, du, 0, dv, 0, du == 2 ? 1 : 0, du == 2 ? 0 : 0x80000000u, dv == 2 ? 1 : 0,
                            dv == 2 ? 0 : 0x80000000u);
    }
    t->batch = gl_scr.batch;
    gl_scr.tex_flush = 1;
}

/* ------------------------------------------------------------ the CPU */

/* the base level read back: its rows (of texels, or of blocks decoded
 * into up to four rows of RGBA texels) into the image in memory */
struct rb_rows {
    u32 hw, w, h, pitch, bytes;
    u8 *img;                        /* the slice */
    u8 *line;                       /* a staging row copied out */
};

static void rb_row(void *ctx, u32 r, const u8 *src)
{
    struct rb_rows *k = (struct rb_rows *)ctx;
    u32 n;
    memcpy(k->line, src, k->bytes);     /* one pass (BAR1 without a read-back buffer) */
    if (gl_th_block(k->hw) == 1) {
        memcpy(k->img + (u64)r * k->pitch, k->line, k->w * gl_th_bytes(k->hw));
        return;
    }
    n = k->h - 4u * r < 4u ? k->h - 4u * r : 4u;
    gl_dxt_decode_row(k->hw, k->line, k->w, n, k->img + (u64)4u * r * k->pitch, k->pitch);
}

/* level (w, h, d) of b bytes a texel from the level before (sw, sh, sd):
 * each byte the rounded mean of its 2 x 2 x 2 (fewer along a dimension
 * already 1) */
static void reduce(const u8 *s, u32 sw, u32 sh, u32 sd, u8 *o, u32 w, u32 h, u32 d, u32 b)
{
    u32 fx = sw / w, fy = sh / h, fz = sd / d, n = fx * fy * fz, x, y, z, k, i, j, m;
    u64 srow = (u64)sw * b, sslice = srow * sh;
    for (z = 0; z < d; z++)
        for (y = 0; y < h; y++)
            for (x = 0; x < w; x++)
                for (k = 0; k < b; k++) {
                    u32 sum = 0;
                    for (m = 0; m < fz; m++)
                        for (j = 0; j < fy; j++)
                            for (i = 0; i < fx; i++)
                                sum += s[(u64)(z * fz + m) * sslice + (u64)(y * fy + j) * srow + (u64)(x * fx + i) * b + k];
                    *o++ = (u8)((sum + n / 2u) / n);
                }
}

/* the same for a level of 32-bit floats (GL 1.4's depth textures): each
 * the mean of its 2 x 2 x 2 (fewer along a dimension already 1) in
 * doubles, rounded to a float */
static void reduce_f(const u8 *s, u32 sw, u32 sh, u32 sd, u8 *o, u32 w, u32 h, u32 d)
{
    u32 fx = sw / w, fy = sh / h, fz = sd / d, n = fx * fy * fz, x, y, z, i, j, m;
    const float *sf = (const float *)(const void *)s;
    float *of = (float *)(void *)o;
    for (z = 0; z < d; z++)
        for (y = 0; y < h; y++)
            for (x = 0; x < w; x++) {
                double sum = 0.0;
                for (m = 0; m < fz; m++)
                    for (j = 0; j < fy; j++)
                        for (i = 0; i < fx; i++)
                            sum += sf[((u64)(z * fz + m) * sh + y * fy + j) * sw + x * fx + i];
                *of++ = (float)(sum / (double)n);
            }
}

/* rows of a level in memory to the upload (w texels of the storage, or of
 * RGBA for the encoder, `pitch` bytes a row) */
struct mem_rows {
    const u8 *img;
    u32 pitch;
};

static void mem_row(void *ctx, u32 r, u8 *dst)
{
    const struct mem_rows *k = (const struct mem_rows *)ctx;
    memcpy(dst, k->img + (u64)r * k->pitch, k->pitch);
}

static const char *th_name(u32 th)
{
    switch (th) {
    case GL_TH_RGBA8: return "RGBA8";
    case GL_TH_RGBX8: return "RGB8";
    case GL_TH_L8: return "L8";
    case GL_TH_A8: return "A8";
    case GL_TH_I8: return "I8";
    case GL_TH_LA8: return "LA8";
    case GL_TH_DXT1_RGB: return "RGB DXT1";
    case GL_TH_DXT1: return "RGBA DXT1";
    case GL_TH_DXT3: return "DXT3";
    case GL_TH_Z32F: return "depth";
    default: return "DXT5";
    }
}

static void cpu_chain(struct gl_context *c, struct gl_texobj *t, u32 fc, u32 base, u32 q,
                      const struct gl_genmip_src *src)
{
    const struct gl_tex_image *bi = gl_tex_image_of(t, fc, base);
    u32 hw = bi->hw, tc = gl_th_block(hw) != 1, b = tc ? 4u : gl_th_bytes(hw);
    u32 three = t->target == GL_TEXTURE_3D, w = bi->w, h = bi->h, d = three ? bi->d : 1u, l, z;
    u64 bytes = (u64)w * h * d * b, t0 = 0, us = 0;
    u8 *img[2] = { NULL, NULL };
    int ok = 1;
    if (gl_scr.os.time_us) t0 = gl_scr.os.time_us(gl_scr.os.ctx);
    /* the base level, then each level alternately in the two images: the
     * second holds level base + 1, the largest after the base */
    if (bytes > 0x7fffffffu || !(img[0] = (u8 *)gl_alloc((u32)bytes)) ||
        !(img[1] = (u8 *)gl_alloc((u32)((u64)mini(w, 1) * mini(h, 1) * (three ? mini(d, 1) : 1u) * b)))) {
        gl_log("texture %u: no memory to generate the levels below a %ux%ux%u level on the CPU", t->name, w, h, d);
        gl_error(c, GL_OUT_OF_MEMORY);
        gl_free(img[0]);
        return;
    }
    if (src) {
        for (z = 0; z < d; z++) src->fill(src->ctx, z, h, img[0] + (u64)z * w * h * b, w * b);
    } else {
        /* read back: the uploads and copies queued before land first */
        struct rb_rows k;
        const struct g3d_tex_fmt *f = gl_tex_fmt(hw);
        k.hw = hw;
        k.w = w;
        k.h = h;
        k.pitch = w * b;
        k.bytes = (w + f->bw - 1u) / f->bw * f->bpb;
        if (!(k.line = (u8 *)gl_alloc(k.bytes + 16u))) {
            gl_error(c, GL_OUT_OF_MEMORY);
            ok = 0;
        }
        for (z = 0; z < d && ok; z++) {
            k.img = img[0] + (u64)z * w * h * b;
            if (gl_tex_get_rows(t, fc, base, z, rb_row, &k)) ok = 0;   /* the channel is lost */
        }
        gl_free(k.line);
        c->stat.gm_rb++;
    }
    for (l = base + 1; l <= q && ok; l++) {
        const u8 *s = img[(l - base - 1) & 1];
        u8 *o = img[(l - base) & 1];
        u32 k = l - base, sw = mini(w, k - 1), sh = mini(h, k - 1), sd = three ? mini(d, k - 1) : 1u;
        u32 lw = mini(w, k), lh = mini(h, k), ld = three ? mini(d, k) : 1u;
        struct mem_rows m;
        if (hw == GL_TH_Z32F) reduce_f(s, sw, sh, sd, o, lw, lh, ld);
        else reduce(s, sw, sh, sd, o, lw, lh, ld, b);
        m.pitch = lw * b;
        for (z = 0; z < ld && ok; z++) {
            m.img = o + (u64)z * lw * lh * b;
            if (tc ? gl_tc_put_rgba(c, t, fc, l, 0, 0, lw, lh, mem_row, &m)
                   : gl_tex_put_rows(t, fc, l, z, 0, 0, lw, lh, mem_row, &m))
                ok = 0;
        }
    }
    gl_free(img[0]);
    gl_free(img[1]);
    if (gl_scr.os.time_us) us = gl_scr.os.time_us(gl_scr.os.ctx) - t0;
    c->stat.gm_cpu++;
    c->stat.gm_cpu_us += us;
    if ((u64)w * h * d >= 65536u && !(c->logged & GL_LOG_GENMIP)) {
        c->logged |= GL_LOG_GENMIP;
        gl_log("texture %u: the levels below a %ux%ux%u %s level generated on the CPU%s in %u us (the first of 64 K "
               "texels or more of this context)", t->name, w, h, d, th_name(hw), src ? "" : " after a read-back",
               (u32)us);
    }
}

/* ------------------------------------------------------------ the entry */

void gl_tex_genmip(struct gl_context *c, struct gl_texobj *t, u32 fc, u32 level, const struct gl_genmip_src *src,
                   u32 texels)
{
    struct gl_tex_image *b;
    u32 three, n, m, q, l, fmt;
    if (!gl_tex_genmip_on(t, level) || gl_scr.lost || !gl_scr.pb) return;
    b = gl_tex_image_of(t, fc, level);
    /* every caller has stored the base level's texels, so it lies in the
     * chain (tex.c gl_tex_image, gl_tex_subimage; teximage.c copy_rect;
     * texcomp.c); one that did not would have nothing to reduce */
    if (!b->w || !b->in_bo) return;
    three = t->target == GL_TEXTURE_3D;
    /* p = base + log2 of the largest size (3.8.8); q = min(p, the maximum level) */
    m = b->w > b->h ? b->w : b->h;
    if (three && b->d > m) m = b->d;
    for (n = 0; m > 1u; m >>= 1) n++;
    q = level + n;
    if (q > (u32)t->max_level) q = (u32)t->max_level;
    if (q >= t->nlvl) q = t->nlvl - 1u;  /* the chain's last (the same unless the base level lies off level 0's) */
    if (q <= level) return;
    for (l = level + 1; l <= q; l++) {   /* defined as glTexImage* defines them (3.8.8) */
        struct gl_tex_image *im = gl_tex_image_of(t, fc, l);
        u32 k = l - level;
        im->w = mini(b->w, k);
        im->h = mini(b->h, k);
        im->d = three ? mini(b->d, k) : 0u;
        im->internal = b->internal;
        im->base = b->base;
        im->hw = b->hw;
        im->in_bo = 1;
        im->border = b->border;
    }
    t->version++;
    if (!texels) return;                /* the base level's texels are undefined: so are theirs */
    if ((fmt = gpu_format(t, b->hw)) != 0) {
        gpu_chain(t, fc, level, q, fmt);
        c->stat.gm_gpu++;
    } else {
        cpu_chain(c, t, fc, level, q, src);
    }
}
