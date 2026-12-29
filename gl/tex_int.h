/* SPDX-License-Identifier: MIT */
/*
 * tex_int.h - what tex.c gives teximage.c (docs/history/plans/gl11-plan.md WP4;
 * GL 1.2's 3D textures, docs/history/plans/gl13-plan.md WP3): the image targets,
 * the image specification shared by glTexImage1D/2D/3D and
 * glCopyTexImage1D/2D, and the texel rows into a level's slice.
 */
#ifndef NV50_GL_TEX_INT_H
#define NV50_GL_TEX_INT_H

#include "gl_int.h"

/* What an image call's target names (GL 1.1 3.8.1, 3.8.2;
 * GL_ARB_texture_cube_map's faces and its proxy, GL_PROXY_TEXTURE_CUBE_MAP;
 * GL 1.2's GL_TEXTURE_3D and GL_PROXY_TEXTURE_3D while gl_has_tex3d): the
 * object and face, or for a
 * proxy target the context's proxy levels (obj NULL). `dims` is a mask of
 * the dimensionalities the call takes (GL_TT_*); a target of another is
 * GL_INVALID_ENUM. */
#define GL_TT_1D  1u
#define GL_TT_2D  2u
#define GL_TT_3D  4u
#define GL_TT_ANY 7u                    /* glGetTexImage, glGetTexLevelParameter */
struct gl_tex_target {
    struct gl_texobj *obj;          /* NULL: a proxy target */
    u32 face;                       /* a cube map's face, +X .. -Z as 0..5 */
    struct gl_tex_image *proxy;     /* the proxy's GL_TEX_LEVELS levels */
    u32 max;                        /* the largest level-0 size of the target */
    u32 dims;                       /* the target's: 1, 2 or 3 */
    u32 cube;                       /* a cube map's face or the cube map proxy: square images */
};
/* 1, or 0 with the error set; proxies: whether proxy targets are allowed */
int gl_tex_target_of(struct gl_context *c, GLenum target, u32 dims, int proxies, struct gl_tex_target *tt);

/* a level the target has: 0 .. log2 of its largest size (3.8.1, 3.8.2,
 * 6.1.3, 6.1.4: GL_INVALID_VALUE beyond; 12 for 1D and 2D, 11 for a cube
 * map's faces, 9 for 3D) */
int gl_tex_level_ok(const struct gl_tex_target *tt, GLint level);

/* level l of face f of t */
struct gl_tex_image *gl_tex_image_of(struct gl_texobj *t, u32 f, u32 l);
/* where level l of face f of t's chain lies (its description into *lv):
 * the offset from the chain's start, Mesa's 2D, cube or 3D layout */
u32 gl_tex_level_of(const struct gl_texobj *t, u32 f, u32 l, struct g3d_tex_level *lv);

/* the base format (enum gl_base) of an internal format, 0: none (table 3.16) */
u32 gl_tex_base_of(GLint internal);

/* glTexImage1D/2D/3D's work after the entry's own checks (3.8.1): dims
 * 1, 2 or 3; level, internal format, size (w, h and d with the border, h
 * 1 for 1D, d 1 for 1D and 2D), border, format and type checked; proxies
 * recorded or zeroed; the level defined and given a place in the chain;
 * pixels (NULL: none) uploaded through the unpack state (a 3D image's
 * slices by the image height and skip images, 1.2.1 3.8.1). Returns the
 * image when it is in the chain (NULL otherwise or on an error). E4 (X2
 * for 3D): a border's texels are dropped, logged once. */
struct gl_tex_image *gl_tex_image(struct gl_context *c, u32 dims, GLenum target, GLint level, GLint internal,
                                  GLsizei w, GLsizei h, GLsizei d, GLint border, GLenum format, GLenum type,
                                  const GLvoid *pixels);

/* glTexSubImage1D/2D/3D (3.8.2): offsets relative to the interior (a
 * border texel is at -1 and at the interior's size: dropped); z and d are
 * 0 and 1 for 1D and 2D */
void gl_tex_subimage(struct gl_context *c, u32 dims, GLenum target, GLint level, GLint x, GLint y, GLint z,
                     GLsizei w, GLsizei h, GLsizei d, GLenum format, GLenum type, const GLvoid *pixels);

/* Texel rows into slice z (0 but for a 3D texture) of level l of face fc
 * of t's chain: rows y .. y + h - 1, columns x .. x + w - 1 of the stored
 * format, produced row by row by row(ctx, r, dst) (r from 0; dst takes w
 * texels of the image's storage), staged in the vertex ring and copied raw
 * by the 2D engine after GRAPH_SERIALIZE (tex.c's upload), into a 3D
 * level's slice at its offset (g3d_tex_zslice). A storage of blocks (the
 * S3TC ones, gl_th_block 4) counts x, y, w, h in blocks and a row is a row
 * of blocks: each block goes as 2 or 4 RAW32 pixels (docs/hw/3d.md
 * "Layout and storage types"). 0, or 1 if the ring gave nothing. */
typedef void (*gl_tex_row_fn)(void *ctx, u32 r, u8 *dst);
int gl_tex_put_rows(struct gl_texobj *t, u32 fc, u32 l, u32 z, u32 x, u32 y, u32 w, u32 h, gl_tex_row_fn row,
                    void *ctx);
/* the same for a 2D level or a face's level of blocks (docs/history/plans/s3tc-plan.md
 * WP2): nbx x nby blocks at block (bx, by), a row of nbx blocks a call */
static __inline int gl_tex_put_blocks(struct gl_texobj *t, u32 fc, u32 l, u32 bx, u32 by, u32 nbx, u32 nby,
                                      gl_tex_row_fn row, void *ctx)
{
    return gl_tex_put_rows(t, fc, l, 0, bx, by, nbx, nby, row, ctx);
}

/* Every row of slice z of level l of face fc, raw: copied by the 2D engine
 * into the staging buffer in bands after GRAPH_SERIALIZE (the uploads and
 * draws queued before have landed), each row handed to row(ctx, r, src)
 * in increasing r with src in the staging buffer (a row of texels of the
 * storage, or of blocks: the level's bx of them). glGetTexImage's and
 * glGetCompressedTexImage's read-back. 0, or 1 when the wait failed (the
 * channel is lost; rows not handed over). */
typedef void (*gl_tex_get_fn)(void *ctx, u32 r, const u8 *src);
int gl_tex_get_rows(struct gl_texobj *t, u32 fc, u32 l, u32 z, gl_tex_get_fn row, void *ctx);
/* the same for rows y .. y + h - 1, columns x .. x + w - 1 of the slice
 * (texels, or blocks for a storage of blocks), row r of them handed over
 * as r from 0 (genmip.c's footprint) */
int gl_tex_get_rect(struct gl_texobj *t, u32 fc, u32 l, u32 z, u32 x, u32 y, u32 w, u32 h, gl_tex_get_fn row,
                    void *ctx);

/* a row of w RGBA bytes (R, G, B, A) into w texels of storage th (table
 * 3.15: L and I from R, A from A) */
void gl_tex_rgba_to_stored(u32 th, const u8 *rgba, u8 *dst, u32 w);
/* a row of w stored texels as RGBA bytes of the image's base format, by
 * GL 1.1's table 6.1 (glGetTexImage): ALPHA (0, 0, 0, A), LUMINANCE (L,
 * 0, 0, 1), LUMINANCE_ALPHA (L, 0, 0, A), INTENSITY (I, 0, 0, 1), RGB (R,
 * G, B, 1), RGBA */
void gl_tex_stored_to_rgba(u32 th, u32 base, const u8 *src, u8 *rgba, u32 w);

/* GL 1.3's compressed textures (texcomp.c; docs/history/plans/s3tc-plan.md WP2,
 * WP3): the base format of a generic compressed internal format (table
 * 3.18; 0 for any other value or before 1.3), of any compressed one (a
 * generic one, or a specific one in force), the internal format a level of
 * dimensionality dims and that border takes for one (3.8.1: a generic
 * format the specific one the GL chooses, D2, or its base format; an S3TC
 * format in 1D, 3D or with a border its base format, D7; others as given),
 * its storage (GL_TH_COUNT: not a specific compressed format), whether a
 * level is stored compressed, its GL_TEXTURE_COMPRESSED_IMAGE_SIZE */
u32 gl_tc_generic_base(GLint internal);
u32 gl_tc_base(GLint internal);
GLint gl_tc_internal(GLint internal, u32 dims, GLint border);
u32 gl_tc_storage(GLint internal);
int gl_tc_level_compressed(const struct gl_tex_image *im);
u32 gl_tc_level_size(const struct gl_tex_image *im);
/* glTexSubImage2D's and glCopyTexSubImage2D's rectangle (x, y) w x h into
 * level im (its bounds checked): the extension's block rule when im is
 * stored compressed; 1, or 0 with GL_INVALID_OPERATION set */
int gl_tc_sub_ok(struct gl_context *c, const struct gl_tex_image *im, GLint x, GLint y, GLsizei w, GLsizei h);
/* An image into a level of S3TC blocks (D1): the w x h texels at texel (x,
 * y) of level l of face fc (x and y multiples of 4), row r of them (r from
 * 0, the lowest first) made by src(ctx, r, dst) as w RGBA bytes (R, G, B,
 * A; an RGB level ignores A), encoded a row of blocks at a time (dxtc.c)
 * and uploaded by gl_tex_put_blocks; the texels a partial block lacks are
 * the rectangle's own repeated (dxtc.h). Counted in the context's
 * statistics. 0, or 1 if the ring gave nothing or no memory was left
 * (GL_OUT_OF_MEMORY) */
int gl_tc_put_rgba(struct gl_context *c, struct gl_texobj *t, u32 fc, u32 l, u32 x, u32 y, u32 w, u32 h,
                   gl_tex_row_fn src, void *ctx);

/* glCopyTex*'s path (teximage.c): 0 the blit where it applies, 1 the
 * read-back always (host tests compare the two) */
extern u32 gl_tex_copy_path;

/* GL 1.4's automatic mipmap generation (genmip.c; 3.8.8,
 * docs/history/plans/gl14-plan.md WP6, D12). gl_tex_genmip_on: an image command
 * that changed level `level` of t must generate (GL_GENERATE_MIPMAP on,
 * the level the base level, below the maximum level; never a proxy's, which
 * has no object). gl_tex_genmip_cpu: levels of storage th of t are
 * computed on the CPU (3D textures, luminance-alpha, the S3TC storages;
 * the 2D engine's bilinear blit for the others: docs/hw/2d.md
 * "Stretched blits", H8). gl_tex_genmip: after such a command, levels
 * base + 1 .. q of face fc (q the last of the chain the base level implies,
 * at most GL_TEXTURE_MAX_LEVEL) defined as glTexImage* would define them
 * with the base level's internal format, border and storage; with
 * `texels` 0 nothing more (the command gave no texels: theirs are
 * undefined), else computed from the base level: by the 2D engine level by
 * level in order on the channel, or on the CPU from `src` (the client's
 * image, which the command still has) or else from the base level read
 * back (gl_tex_get_rows; an S3TC level decoded by the card's rule), each
 * texel the rounded mean of its 2 x 2 (2 x 2 x 2) texels, uploaded (S3TC
 * levels encoded again, gl_tc_put_rgba). */
struct gl_genmip_src {
    /* the base level's slice z: h rows `pitch` bytes apart, each its w
     * texels of the storage (RGBA bytes for a storage of blocks) */
    void (*fill)(void *ctx, u32 z, u32 h, u8 *dst, u32 pitch);
    void *ctx;
    /* 1: the texels as stored (glCompressedTexImage2D's blocks decoded);
     * 0: RGBA before the encoding of an S3TC level (glTexImage2D's), which
     * the levels a face keeps (below) must not come from */
    u32 stored;
};
int gl_tex_genmip_on(const struct gl_texobj *t, u32 level);
int gl_tex_genmip_cpu(const struct gl_texobj *t, u32 th);
void gl_tex_genmip(struct gl_context *c, struct gl_texobj *t, u32 fc, u32 level, const struct gl_genmip_src *src,
                   u32 texels);
/* The same after a sub-image command that changed only the w x h x d
 * texels at (x, y, z) of the base level (d 1 and z 0 but in 3D; inside
 * the level): on the CPU's path, when the face keeps what its last chain
 * made (below), only the texels of each level whose box of the level
 * before touches what changed are made again and uploaded (the base level
 * read back over the footprint, S3TC blocks encoded again whole), the
 * same bytes as the whole chain; else gl_tex_genmip. */
void gl_tex_genmip_rect(struct gl_context *c, struct gl_texobj *t, u32 fc, u32 level, u32 x, u32 y, u32 z, u32 w,
                        u32 h, u32 d);
/* What a face keeps (genmip.c): after a whole chain on the CPU from a base
 * level of gl_genmip_fp_min texels or more, the base level, the last
 * level and the storage it was made for, and in process memory the
 * levels of gl_genmip_keep_max texels or fewer as made before any
 * encoding. Every write into a level of the face but the base level's of
 * a command that generates after it drops it (gl_tex_genmip_wrote: tex.c
 * gl_tex_put_rows, teximage.c's blits), so do a chain on another path, a
 * generation that fails and the chain's end (gl_tex_genmip_drop, fc
 * GL_GM_FACES every face's). */
struct gl_genmip_keep;
#define GL_GM_FACES 0xffffffffu
void gl_tex_genmip_drop(struct gl_texobj *t, u32 fc);
void gl_tex_genmip_wrote_(struct gl_texobj *t, u32 fc, u32 l);
static __inline void gl_tex_genmip_wrote(struct gl_texobj *t, u32 fc, u32 l)
{
    if (t->gm) gl_tex_genmip_wrote_(t, fc, l);
}
/* the generation's path (genmip.c): 0 the 2D engine where it applies, 1
 * the CPU always (host tests compare the two); the base level's texels
 * from which a face keeps its chain (16384; ~0 never, host tests compare)
 * and the largest level it keeps (1024 texels) */
extern u32 gl_genmip_path, gl_genmip_fp_min, gl_genmip_keep_max;

/* GL_EXT_paletted_texture's images (pal.c; docs/history/plans/paletted.md 3.3):
 * is `internal` one of GL_COLOR_INDEX1..16_EXT; the data an index level
 * takes (GL_COLOR_INDEX of an integer type: 1, or 0 with the error, G4);
 * a level defined with an index format gets its index buffer (0, or 1
 * with GL_OUT_OF_MEMORY); the indices of a rectangle stored from the
 * client's image (the arguments of tex.c's upload) and converted when the
 * chain is current with the table in force (0, or 1 with the error);
 * glGetTexImage of an index level (G7) */
int gl_pal_is_index(GLint internal);
int gl_pal_data_ok(struct gl_context *c, GLenum format, GLenum type);
void gl_pal_image_free(struct gl_tex_image *im);
int gl_pal_level(struct gl_context *c, struct gl_texobj *t, struct gl_tex_image *im, u32 level);
int gl_pal_store(struct gl_context *c, struct gl_texobj *t, u32 fc, u32 l, u32 x, u32 y, u32 z, u32 w, u32 h, u32 d,
                 GLenum type, const GLvoid *pixels, u32 iw, u32 ih, u32 sx, u32 sy, u32 sz, u32 three);
int gl_pal_get_rows(struct gl_context *c, struct gl_texobj *t, const struct gl_tex_image *im, GLenum format,
                    GLenum type, GLvoid *pixels, u32 three);

#endif /* NV50_GL_TEX_INT_H */
