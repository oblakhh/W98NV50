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
 *   commands upload (S3TC levels encoded again, texcomp.c gl_tc_put_rgba);
 * - after a sub-image on the CPU's path (cpu_rect, gl_tex_genmip_rect):
 *   when the face keeps a record of its last whole chain (struct
 *   gl_genmip_keep, the contract in tex_int.h), only the texels of each
 *   level whose box touches what changed, from the base level read back
 *   over the footprint widened by what the levels below read and from the
 *   small levels kept in memory, S3TC blocks encoded again whole: the same
 *   bytes as the whole chain (gl/design.md 5 "Mipmap generation").
 * GL_GENERATE_MIPMAP_HINT is kept and answered (state.c, get.c) and chooses
 * nothing (D12): both paths are 2 x 2 box filters, 3.8.8's recommendation.
 *
 * A context counts the chains it generated on each path and the CPU's time
 * (the footprints among them) and logs them at its end (context.c); the
 * first whole CPU chain from a base level of 64 K texels or more is
 * logged with its time.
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
    /* never below a colour index image: an average of indices is no index
     * (GL_EXT_paletted_texture; docs/history/plans/paletted.md G12, pal.c logs it) */
    return t && t->gen_mipmap && (GLint)level == t->base_level && t->base_level < t->max_level &&
           level < GL_TEX_LEVELS && t->img[level].base != GL_BASE_INDEX;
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

u32 gl_genmip_fp_min = 16384u;          /* tex_int.h: a base level of fewer texels makes its chain whole always */
u32 gl_genmip_keep_max = 1024u;         /* tex_int.h: the largest level a face keeps in process memory */

/* a box of a level's texels: [x0, x1) x [y0, y1) x [z0, z1) */
struct gm_box {
    u32 x0, y0, z0, x1, y1, z1;
};

/* the texels of box r of a level in process memory, b bytes each (RGBA
 * for a storage of blocks), its rows then its slices one after the other */
struct gm_img {
    u8 *p;
    struct gm_box r;
    u32 b;
};

/* what a face keeps (tex_int.h): one allocation, its levels after it */
struct gl_genmip_keep {
    struct gl_genmip_keep *next;    /* the object's other faces' */
    u32 fc, base, q, hw, w, h, d;   /* the face, the base and last levels, the storage, the base level's size */
    u32 s;                          /* the first level kept (q + 1: none, the record alone) */
    u32 busy;                       /* the generation's own uploads (gl_tex_genmip_wrote_) */
    u8 *lvl[GL_TEX_LEVELS];         /* levels s .. q, whole, as made before any encoding */
};

static u32 box_n(const struct gm_box *a)
{
    return (a->x1 - a->x0) * (a->y1 - a->y0) * (a->z1 - a->z0);
}

static void box_hull(struct gm_box *a, const struct gm_box *o)
{
    if (o->x0 < a->x0) a->x0 = o->x0;
    if (o->y0 < a->y0) a->y0 = o->y0;
    if (o->z0 < a->z0) a->z0 = o->z0;
    if (o->x1 > a->x1) a->x1 = o->x1;
    if (o->y1 > a->y1) a->y1 = o->y1;
    if (o->z1 > a->z1) a->z1 = o->z1;
}

/* a box of a w x h level out to whole 4 x 4 blocks */
static void box_blocks(struct gm_box *a, u32 w, u32 h)
{
    a->x0 &= ~3u;
    a->y0 &= ~3u;
    a->x1 = (a->x1 + 3u) & ~3u;
    a->y1 = (a->y1 + 3u) & ~3u;
    if (a->x1 > w) a->x1 = w;
    if (a->y1 > h) a->y1 = h;
}

/* level base + k of a chain whose base level is w x h x d, whole */
static void level_box(u32 w, u32 h, u32 d, u32 k, struct gm_box *a)
{
    a->x0 = a->y0 = a->z0 = 0;
    a->x1 = mini(w, k);
    a->y1 = mini(h, k);
    a->z1 = mini(d, k);
}

/* the texels of box `a` of level (w, h, d) into image o, each the rounded
 * mean of its fx x fy x fz texels of level (sw, sh, sd) in image s (f the
 * ratio of the sizes, sw / w: 2, or 1 along a dimension already 1), a byte
 * at a time (every colour storage's components are bytes), or for a level
 * of 32-bit floats (GL 1.4's depth textures) the mean in doubles rounded
 * to a float: the whole chain's arithmetic and the footprint's */
static void reduce(const struct gm_img *s, u32 sw, u32 sh, u32 sd, struct gm_img *o, const struct gm_box *a, u32 w,
                   u32 h, u32 d, int flt)
{
    u32 fx = sw / w, fy = sh / h, fz = sd / d, n = fx * fy * fz, b = o->b, x, y, z, k, i, j, m;
    u64 srow = (u64)(s->r.x1 - s->r.x0) * b, ssl = srow * (s->r.y1 - s->r.y0);
    u64 orow = (u64)(o->r.x1 - o->r.x0) * b, osl = orow * (o->r.y1 - o->r.y0);
    for (z = a->z0; z < a->z1; z++)
        for (y = a->y0; y < a->y1; y++) {
            u8 *op = o->p + (z - o->r.z0) * osl + (y - o->r.y0) * orow + (u64)(a->x0 - o->r.x0) * b;
            const u8 *sp = s->p + (z * fz - s->r.z0) * ssl + (y * fy - s->r.y0) * srow;
            for (x = a->x0; x < a->x1; x++) {
                const u8 *q = sp + (u64)(x * fx - s->r.x0) * b;
                if (flt) {
                    double sum = 0.0;
                    float v;
                    for (m = 0; m < fz; m++)
                        for (j = 0; j < fy; j++)
                            for (i = 0; i < fx; i++) {
                                memcpy(&v, q + m * ssl + j * srow + (u64)i * b, 4);
                                sum += v;
                            }
                    v = (float)(sum / (double)n);
                    memcpy(op, &v, 4);
                    op += 4;
                    continue;
                }
                for (k = 0; k < b; k++) {
                    u32 sum = 0;
                    for (m = 0; m < fz; m++)
                        for (j = 0; j < fy; j++)
                            for (i = 0; i < fx; i++) sum += q[m * ssl + j * srow + (u64)i * b + k];
                    *op++ = (u8)((sum + n / 2u) / n);
                }
            }
        }
}

/* the base level read back: the rows of a box of one slice (of texels,
 * or of blocks decoded into up to four rows of RGBA texels) into an image */
struct rb_rows {
    u32 hw, w, h, pitch, bytes;
    u8 *img;                        /* the slice's first row */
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

/* box o->r of the base level (whole blocks of a storage of blocks) read
 * back into image o (gl_tex_get_rect: the uploads and copies queued
 * before land first); 0, 1 no memory, 2 the channel is lost */
static int read_box(struct gl_texobj *t, u32 fc, u32 base, struct gm_img *o)
{
    const struct gl_tex_image *bi = gl_tex_image_of(t, fc, base);
    const struct g3d_tex_fmt *f = gl_tex_fmt(bi->hw);
    u32 tc = gl_th_block(bi->hw) != 1, w = o->r.x1 - o->r.x0, h = o->r.y1 - o->r.y0, z;
    struct rb_rows k;
    int r = 0;
    k.hw = bi->hw;
    k.w = w;
    k.h = h;
    k.pitch = w * o->b;
    k.bytes = (w + f->bw - 1u) / f->bw * f->bpb;
    if (!(k.line = (u8 *)gl_alloc(k.bytes + 16u))) return 1;
    for (z = o->r.z0; z < o->r.z1 && !r; z++) {
        k.img = o->p + (u64)(z - o->r.z0) * h * k.pitch;
        if (tc ? gl_tex_get_rect(t, fc, base, z, o->r.x0 / 4u, o->r.y0 / 4u, (w + 3u) / 4u, (h + 3u) / 4u, rb_row, &k)
               : gl_tex_get_rect(t, fc, base, z, o->r.x0, o->r.y0, w, h, rb_row, &k))
            r = 2;
    }
    gl_free(k.line);
    return r;
}

/* rows of an image in memory to the upload (texels of the storage, or
 * RGBA for the encoder) */
struct mem_rows {
    const u8 *row0;                 /* the box's first row in the slice */
    u64 pitch;
    u32 bytes;
};

static void mem_row(void *ctx, u32 r, u8 *dst)
{
    const struct mem_rows *k = (const struct mem_rows *)ctx;
    memcpy(dst, k->row0 + (u64)r * k->pitch, k->bytes);
}

/* box `a` of level l from image m, uploaded as the image commands upload:
 * the rows of each slice, or encoded (texcomp.c gl_tc_put_rgba; a box of
 * whole blocks); 0, or 1 (the ring gave nothing, no memory) */
static int put_box(struct gl_context *c, struct gl_texobj *t, u32 fc, u32 l, const struct gm_img *m,
                   const struct gm_box *a)
{
    u32 tc = gl_th_block(gl_tex_image_of(t, fc, l)->hw) != 1, z, w = a->x1 - a->x0, h = a->y1 - a->y0;
    struct mem_rows k;
    k.pitch = (u64)(m->r.x1 - m->r.x0) * m->b;
    k.bytes = w * m->b;
    for (z = a->z0; z < a->z1; z++) {
        k.row0 = m->p + ((u64)(z - m->r.z0) * (m->r.y1 - m->r.y0) + (a->y0 - m->r.y0)) * k.pitch +
                 (u64)(a->x0 - m->r.x0) * m->b;
        if (tc ? gl_tc_put_rgba(c, t, fc, l, a->x0, a->y0, w, h, mem_row, &k)
               : gl_tex_put_rows(t, fc, l, z, a->x0, a->y0, w, h, mem_row, &k))
            return 1;
    }
    return 0;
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

/* ------------------------------------------------------------ what a face keeps */

static struct gl_genmip_keep *keep_of(const struct gl_texobj *t, u32 fc)
{
    struct gl_genmip_keep *k = t->gm;
    while (k && k->fc != fc) k = k->next;
    return k;
}

void gl_tex_genmip_drop(struct gl_texobj *t, u32 fc)
{
    struct gl_genmip_keep **p = &t->gm, *k;
    while ((k = *p) != NULL) {
        if (fc == GL_GM_FACES || k->fc == fc) {
            *p = k->next;
            gl_free(k);
        } else {
            p = &k->next;
        }
    }
}

void gl_tex_genmip_wrote_(struct gl_texobj *t, u32 fc, u32 l)
{
    const struct gl_genmip_keep *k = keep_of(t, fc);
    if (!k || k->busy) return;
    /* the base level's texels of a command that generates after them: the
     * generation takes what is kept, or drops it */
    if (l == k->base && gl_tex_genmip_on(t, l)) return;
    gl_tex_genmip_drop(t, fc);
}

/* a new record of face fc's chain base .. q from a base level of w x h x
 * d texels (b bytes each in memory), with room for its levels of
 * gl_genmip_keep_max texels or fewer; NULL: none (a small base level, no
 * memory) */
static struct gl_genmip_keep *keep_new(u32 fc, u32 base, u32 q, u32 hw, u32 w, u32 h, u32 d, u32 b)
{
    struct gl_genmip_keep *k;
    struct gm_box a;
    u32 l, s = q + 1u;
    u64 bytes = 0;
    u8 *p;
    if ((u64)w * h * d < gl_genmip_fp_min) return NULL;
    for (l = base + 1u; l <= q; l++) {
        level_box(w, h, d, l - base, &a);
        if (s > q && box_n(&a) <= gl_genmip_keep_max) s = l;
        if (s <= l) bytes += (u64)box_n(&a) * b;
    }
    if (bytes > 0x1000000u || !(k = (struct gl_genmip_keep *)gl_alloc((u32)(sizeof *k + bytes)))) return NULL;
    memset(k, 0, sizeof *k);
    k->fc = fc;
    k->base = base;
    k->q = q;
    k->hw = hw;
    k->w = w;
    k->h = h;
    k->d = d;
    k->s = s;
    for (p = (u8 *)(k + 1), l = s; l <= q; l++) {
        level_box(w, h, d, l - base, &a);
        k->lvl[l] = p;
        p += (u64)box_n(&a) * b;
    }
    return k;
}

/* ------------------------------------------------------------ the whole chain */

static void cpu_chain(struct gl_context *c, struct gl_texobj *t, u32 fc, u32 base, u32 q,
                      const struct gl_genmip_src *src)
{
    const struct gl_tex_image *bi = gl_tex_image_of(t, fc, base);
    u32 hw = bi->hw, tc = gl_th_block(hw) != 1, b = tc ? 4u : gl_th_bytes(hw);
    u32 three = t->target == GL_TEXTURE_3D, w = bi->w, h = bi->h, d = three ? bi->d : 1u, l, z;
    u64 bytes = (u64)w * h * d * b, t0 = 0, us = 0;
    u8 *img[2] = { NULL, NULL };
    struct gl_genmip_keep *keep;
    struct gm_img m[2];
    int ok = 1, r;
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
    keep = src && !src->stored ? NULL : keep_new(fc, base, q, hw, w, h, d, b);   /* what a read-back gives only */
    m[0].p = img[0];
    m[0].b = m[1].b = b;
    level_box(w, h, d, 0, &m[0].r);
    if (src) {
        for (z = 0; z < d; z++) src->fill(src->ctx, z, h, img[0] + (u64)z * w * h * b, w * b);
    } else {
        if ((r = read_box(t, fc, base, &m[0])) != 0) {
            if (r == 1) gl_error(c, GL_OUT_OF_MEMORY);
            ok = 0;                     /* or the channel is lost */
        }
        c->stat.gm_rb++;
    }
    for (l = base + 1; l <= q && ok; l++) {
        u32 k = l - base;
        m[0].p = img[(k - 1) & 1];
        m[1].p = img[k & 1];
        level_box(w, h, d, k - 1, &m[0].r);
        level_box(w, h, d, k, &m[1].r);
        reduce(&m[0], m[0].r.x1, m[0].r.y1, m[0].r.z1, &m[1], &m[1].r, m[1].r.x1, m[1].r.y1, m[1].r.z1,
               hw == GL_TH_Z32F);
        if (keep && l >= keep->s) memcpy(keep->lvl[l], m[1].p, (u64)box_n(&m[1].r) * b);
        if (put_box(c, t, fc, l, &m[1], &m[1].r)) ok = 0;
    }
    gl_free(img[0]);
    gl_free(img[1]);
    if (keep && ok && !gl_scr.lost) {   /* the record of the chain made, its small levels with it */
        keep->next = t->gm;
        t->gm = keep;
    } else {
        gl_free(keep);
    }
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

/* ------------------------------------------------------------ the footprint */

/* Box fp of the base level changed (gl_tex_genmip_rect), face fc keeps k.
 * Level j's texels that change, D[j], are those whose box in level j - 1
 * meets D[j - 1] (D[0] fp, out to whole blocks in S3TC); an S3TC level is
 * encoded again over D[j] out to whole blocks, B[j] (B[j] = D[j]
 * uncompressed). A kept level (j >= s) is made over D[j] in its image,
 * which holds the rest of it; a level above s is made in a box R[j] that
 * holds B[j] and every texel the level below reads, from R[j - 1]; R[0]
 * is read back from the base level. Each texel's value is the whole
 * chain's (the same reduce from the same texels), so each block's
 * encoding is too. 0: done; 1: not taken (another chain, or R[0] more than
 * half of the base level), nothing written; 2: failed (no memory, the
 * ring, the channel), maybe after a write */
static int cpu_rect(struct gl_context *c, struct gl_texobj *t, u32 fc, u32 base, u32 q, struct gl_genmip_keep *k,
                    const struct gm_box *fp)
{
    const struct gl_tex_image *bi = gl_tex_image_of(t, fc, base);
    u32 hw = bi->hw, tc = gl_th_block(hw) != 1, b = tc ? 4u : gl_th_bytes(hw);
    u32 three = t->target == GL_TEXTURE_3D, w = bi->w, h = bi->h, d = three ? bi->d : 1u;
    u32 n = q - base, s = k->s - base, e, j;
    struct gm_box lv[GL_TEX_LEVELS], dj[GL_TEX_LEVELS], bj[GL_TEX_LEVELS], rj[GL_TEX_LEVELS], cov, sb;
    struct gm_img prev, cur, kept, sk;
    int r = 0;
    if (k->base != base || k->q != q || k->hw != hw || k->w != w || k->h != h || k->d != d) return 1;
    for (j = 0; j <= n; j++) level_box(w, h, d, j, &lv[j]);
    /* what changes, level by level, to the last level where anything does */
    dj[0] = *fp;
    if (tc) box_blocks(&dj[0], w, h);
    bj[0] = dj[0];
    for (e = 0, j = 1; j <= n; j++) {
        u32 fx = lv[j - 1].x1 / lv[j].x1, fy = lv[j - 1].y1 / lv[j].y1, fz = lv[j - 1].z1 / lv[j].z1;
        struct gm_box *a = &dj[j];
        const struct gm_box *p = &dj[j - 1];
        a->x0 = p->x0 / fx;
        a->y0 = p->y0 / fy;
        a->z0 = p->z0 / fz;
        a->x1 = (p->x1 - 1u) / fx + 1u;
        a->y1 = (p->y1 - 1u) / fy + 1u;
        a->z1 = (p->z1 - 1u) / fz + 1u;
        if (a->x1 > lv[j].x1) a->x1 = lv[j].x1;
        if (a->y1 > lv[j].y1) a->y1 = lv[j].y1;
        if (a->z1 > lv[j].z1) a->z1 = lv[j].z1;
        if (a->x0 >= a->x1 || a->y0 >= a->y1 || a->z0 >= a->z1) break;   /* texels no box reads */
        bj[j] = *a;
        if (tc) box_blocks(&bj[j], lv[j].x1, lv[j].y1);
        e = j;
    }
    if (!e) return 0;                   /* nothing below changes */
    /* what each level above s holds, from the last level that changes up */
    cov = e >= s ? dj[e] : bj[e];
    if (e < s) rj[e] = cov;
    for (j = e; j-- > 0;) {
        u32 fx = lv[j].x1 / lv[j + 1].x1, fy = lv[j].y1 / lv[j + 1].y1, fz = lv[j].z1 / lv[j + 1].z1;
        if (j >= s) {                   /* kept whole: level j + 1 reads it there */
            cov = dj[j];
            continue;
        }
        sb.x0 = cov.x0 * fx;
        sb.y0 = cov.y0 * fy;
        sb.z0 = cov.z0 * fz;
        sb.x1 = cov.x1 * fx;
        sb.y1 = cov.y1 * fy;
        sb.z1 = cov.z1 * fz;
        if (j) box_hull(&sb, &bj[j]);
        else if (tc) box_blocks(&sb, w, h);
        rj[j] = cov = sb;
    }
    if (2u * (u64)box_n(&rj[0]) > (u64)box_n(&lv[0])) return 1;    /* most of the base level: the whole chain */
    prev.b = cur.b = kept.b = sk.b = b;
    prev.r = rj[0];
    cur.p = NULL;
    k->busy = 1;                        /* its own uploads keep it */
    if (!(prev.p = (u8 *)gl_alloc(box_n(&rj[0]) * b)) || read_box(t, fc, base, &prev)) r = 2;
    for (j = 1; j <= e && !r; j++) {
        const struct gm_img *si = &prev;
        struct gm_img *oi;
        const struct gm_box *a;
        if (j - 1 >= s) {               /* from the kept level before */
            sk.p = k->lvl[base + j - 1];
            sk.r = lv[j - 1];
            si = &sk;
        }
        if (j >= s) {                   /* into the kept level, what changes */
            kept.p = k->lvl[base + j];
            kept.r = lv[j];
            oi = &kept;
            a = &dj[j];
        } else {
            cur.r = rj[j];
            if (!(cur.p = (u8 *)gl_alloc(box_n(&rj[j]) * b))) {
                r = 2;
                break;
            }
            oi = &cur;
            a = &rj[j];
        }
        reduce(si, lv[j - 1].x1, lv[j - 1].y1, lv[j - 1].z1, oi, a, lv[j].x1, lv[j].y1, lv[j].z1, hw == GL_TH_Z32F);
        if (put_box(c, t, fc, base + j, oi, &bj[j])) r = 2;
        if (j < s) {
            gl_free(prev.p);
            prev = cur;
            cur.p = NULL;
        }
    }
    gl_free(prev.p);
    gl_free(cur.p);
    k->busy = 0;
    return r;
}

/* ------------------------------------------------------------ the entry */

/* gl_tex_genmip and gl_tex_genmip_rect: fp the box that changed, NULL the whole level */
static void genmip(struct gl_context *c, struct gl_texobj *t, u32 fc, u32 level, const struct gl_genmip_src *src,
                   u32 texels, const struct gm_box *fp)
{
    struct gl_tex_image *b;
    struct gl_genmip_keep *k;
    u32 three, n, m, q, l, fmt;
    u64 t0 = 0;
    if (!gl_tex_genmip_on(t, level) || gl_scr.lost || !gl_scr.pb) {
        if (t) gl_tex_genmip_drop(t, fc);
        return;
    }
    b = gl_tex_image_of(t, fc, level);
    /* every caller has stored the base level's texels, so it lies in the
     * chain (tex.c gl_tex_image, gl_tex_subimage; teximage.c copy_rect;
     * texcomp.c); one that did not would have nothing to reduce */
    if (!b->w || !b->in_bo) {
        gl_tex_genmip_drop(t, fc);
        return;
    }
    three = t->target == GL_TEXTURE_3D;
    /* p = base + log2 of the largest size (3.8.8); q = min(p, the maximum level) */
    m = b->w > b->h ? b->w : b->h;
    if (three && b->d > m) m = b->d;
    for (n = 0; m > 1u; m >>= 1) n++;
    q = level + n;
    if (q > (u32)t->max_level) q = (u32)t->max_level;
    if (q >= t->nlvl) q = t->nlvl - 1u;  /* the chain's last (the same unless the base level lies off level 0's) */
    if (q <= level) {
        gl_tex_genmip_drop(t, fc);
        return;
    }
    for (l = level + 1; l <= q; l++) {   /* defined as glTexImage* defines them (3.8.8) */
        struct gl_tex_image *im = gl_tex_image_of(t, fc, l);
        u32 j = l - level;
        im->w = mini(b->w, j);
        im->h = mini(b->h, j);
        im->d = three ? mini(b->d, j) : 0u;
        im->internal = b->internal;
        im->base = b->base;
        im->hw = b->hw;
        im->in_bo = 1;
        im->border = b->border;
    }
    t->version++;
    if (!texels) {                      /* the base level's texels are undefined: so are theirs */
        gl_tex_genmip_drop(t, fc);
        return;
    }
    if ((fmt = gpu_format(t, b->hw)) != 0) {
        gl_tex_genmip_drop(t, fc);
        gpu_chain(t, fc, level, q, fmt);
        c->stat.gm_gpu++;
        return;
    }
    if (fp && !src && (k = keep_of(t, fc)) != NULL) {
        int r;
        if (gl_scr.os.time_us) t0 = gl_scr.os.time_us(gl_scr.os.ctx);
        r = cpu_rect(c, t, fc, level, q, k, fp);
        if (!r) {
            c->stat.gm_cpu++;
            c->stat.gm_rb++;
            c->stat.gm_fp++;
            if (gl_scr.os.time_us) c->stat.gm_cpu_us += gl_scr.os.time_us(gl_scr.os.ctx) - t0;
            return;
        }
        /* not taken, or failed: the whole chain (which reports what fails again) */
    }
    gl_tex_genmip_drop(t, fc);
    cpu_chain(c, t, fc, level, q, src);
}

void gl_tex_genmip(struct gl_context *c, struct gl_texobj *t, u32 fc, u32 level, const struct gl_genmip_src *src,
                   u32 texels)
{
    genmip(c, t, fc, level, src, texels, NULL);
}

void gl_tex_genmip_rect(struct gl_context *c, struct gl_texobj *t, u32 fc, u32 level, u32 x, u32 y, u32 z, u32 w,
                        u32 h, u32 d)
{
    const struct gl_tex_image *b;
    struct gm_box a;
    u32 bd;
    if (!t) return;
    b = gl_tex_image_of(t, fc, level);
    bd = t->target == GL_TEXTURE_3D ? b->d : 1u;
    a.x0 = x;
    a.y0 = y;
    a.z0 = z;
    a.x1 = x + w;
    a.y1 = y + h;
    a.z1 = z + d;
    /* a box inside the level, or the whole level */
    genmip(c, t, fc, level, NULL, 1, w && h && d && a.x1 <= b->w && a.y1 <= b->h && a.z1 <= bd && a.x1 > x &&
                                         a.y1 > y && a.z1 > z ? &a : NULL);
}
