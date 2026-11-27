/* SPDX-License-Identifier: MIT */
/*
 * g3d_tex.h - textures for the NV84 3D engine (G84_3D, class 0x8297):
 * the block-linear layout of a 2D, cube or 3D mip chain, TIC entries (the
 * texture headers) and TSC entries (the samplers), built from
 * descriptions that name no API. Shared as source by the Direct3D HAL
 * (hal32/d3d/texture.c, which maps Direct3D's formats and texture stage
 * states onto these through hal32/d3d/texmap.h) and the OpenGL driver
 * (gl/, from step G5): docs/history/plans/opengl-plan.md section 4.2. Moved
 * out of texture.c in step G3; hal32/tests/test_texmap.c holds it to the
 * words and offsets the HAL produced before, pushbuf/tests/test_g3d_tex.c
 * to Mesa's formulas. Mesa references are to
 * ref/mesa/src/gallium/drivers/nouveau/nv50/nv50_<file>.c.
 *
 * Only arithmetic and entry words live here: the buffers, the CPU writes
 * into the client's TIC/TSC table (G3D_TXC_SIZE, g3d.h), the caches of
 * entries and the flushes before a draw (g3d_tex_flush) are the client's.
 * 32-bit clients only, like g3d.h; needs -Icore.
 */
#ifndef NV50_G3D_TEX_H
#define NV50_G3D_TEX_H

#include "nv50core/types.h"
#include "hw/nv50_defs.h"

/* ------------------------------------------------------------ formats */

/* TIC word 0 (nv50_tex.c nv50_create_texture_view, tic[0]): the
 * component sizes (NV_TIC_0_COMPONENTS_SIZES_*), each component's data
 * type (NV_G80_TIC_TYPE_*) and where the sampled x, y, z, w come from
 * (NV_G80_TIC_SOURCE_*), as nv50_formats.c spells its rows. For a client
 * format the table below does not hold (GL's luminance, alpha and
 * intensity formats: Mesa's L8_UNORM, A8_UNORM, I8_UNORM rows). */
#define G3D_TIC0(c, r, g, b, a, x, y, z, w)                                                                    \
    (NV_TIC_0_COMPONENTS_SIZES_##c | NV_G80_TIC_TYPE_##r << NV_TIC_0_R_DATA_TYPE__SHIFT |                     \
     NV_G80_TIC_TYPE_##g << NV_TIC_0_G_DATA_TYPE__SHIFT | NV_G80_TIC_TYPE_##b << NV_TIC_0_B_DATA_TYPE__SHIFT | \
     NV_G80_TIC_TYPE_##a << NV_TIC_0_A_DATA_TYPE__SHIFT | NV_G80_TIC_SOURCE_##x << NV_TIC_0_X_SOURCE__SHIFT |  \
     NV_G80_TIC_SOURCE_##y << NV_TIC_0_Y_SOURCE__SHIFT | NV_G80_TIC_SOURCE_##z << NV_TIC_0_Z_SOURCE__SHIFT |   \
     NV_G80_TIC_SOURCE_##w << NV_TIC_0_W_SOURCE__SHIFT)
/* a Z32_FLOAT depth buffer sampled as its depth in x, y and z (Mesa's
 * ZX(A, Z32_FLOAT, Z32_FLOAT, R, R, R, xx, FLOAT, ZF32) row): the HAL's
 * Z lock pass (hal32/d3d/zpass.c), with G3D_TEX_RECT. The ZF32 TIC is for
 * memory of a Z kind (0x40); gl/'s depth textures in kind 0x70 are
 * G3D_TF_Z32F's R32_FLOAT */
#define G3D_TIC0_Z32F G3D_TIC0(ZF32, FLOAT, UINT, UINT, UINT, R, R, R, ONE_FLOAT)

/* A format as the 3D engine samples it and the 2D engine copies its rows
 * raw (the copy does not convert: it moves bpb / cpb pixels of `copy` per
 * block). */
struct g3d_tex_fmt {
    u32 tic0;           /* TIC word 0 */
    u32 bw;             /* block width and height in texels: 1, or 4 (DXT) */
    u32 bpb;            /* bytes per block (per texel when bw is 1) */
    u32 copy;           /* NV_G80_SURFACE_FORMAT_* of a raw 2D-engine copy */
    u32 cpb;            /* that format's bytes per pixel */
};

/* The formats both drivers sample, by memory order (lowest byte first in
 * the name's reverse: BGRA8 is B in byte 0, D3D's A8R8G8B8). Each entry
 * is the nv50_formats.c row named, where one exists; the rest are the
 * HAL's, verified on the card where docs/hw/3d.md says. */
#define G3D_TF_BGRA8        0   /* B8G8R8A8_UNORM: D3D A8R8G8B8 */
#define G3D_TF_BGRX8        1   /* B8G8R8X8_UNORM: X8R8G8B8 */
#define G3D_TF_B5G6R5       2   /* B5G6R5_UNORM: R5G6B5 */
#define G3D_TF_BGR5A1       3   /* B5G5R5A1_UNORM: A1R5G5B5 */
#define G3D_TF_BGR5X1       4   /* B5G5R5X1_UNORM: X1R5G5B5 */
#define G3D_TF_BGRA4        5   /* B4G4R4A4_UNORM: A4R4G4B4 */
#define G3D_TF_BGRX4        6   /* B4G4R4X4_UNORM: X4R4G4B4 */
#define G3D_TF_DUDV8        7   /* bump du, dv: G8R8 signed, z and w read 1 (shader/frontend/design.md: L in .z): V8U8 */
#define G3D_TF_DUDV8_L8     8   /* du, dv signed, luminance unsigned in z: X8L8V8U8, and L6V5U5's converted copy */
#define G3D_TF_RGBA8_SNORM  9   /* R8G8B8A8_SNORM: Q8W8V8U8 */
#define G3D_TF_DUDV16       10  /* R16_G16 signed, z and w read 1 (Mesa's R16G16_SNORM has z 0): V16U16 */
#define G3D_TF_DXT1         11  /* DXT1_RGBA */
#define G3D_TF_DXT3         12  /* DXT3_RGBA: also D3D's DXT2 (premultiplied; sampling ignores it) */
#define G3D_TF_DXT5         13  /* DXT5_RGBA: also DXT4 */
#define G3D_TF_RGBA8        14  /* R8G8B8A8_UNORM: GL's RGBA unsigned bytes (gl/tex.c; sampled on the card in G5,
                                 * gl-gpu tex, 2026-11-15) */
#define G3D_TF_RGBX8        15  /* R8G8B8X8_UNORM: GL's RGB, alpha read as one (gl/tex.c; the same) */
#define G3D_TF_DXT1_RGB     16  /* DXT1_RGB: GL's COMPRESSED_RGB_S3TC_DXT1_EXT, alpha read as one (gl/tex.c;
                                 * docs/history/plans/s3tc-plan.md 3.4, its T1 on the card) */
#define G3D_TF_Z32F         17  /* a depth texture of 32-bit floats (GL 1.4's, docs/history/plans/gl14-plan.md D7) in
                                 * kind 0x70: TIC R32 FLOAT with R R R ONE_FLOAT, Mesa's L32_FLOAT row (GL's
                                 * luminance mode; the client composes the intensity and alpha modes,
                                 * R R R R and ZERO ZERO ZERO R, Mesa's I32_FLOAT and A32_FLOAT, as for L8, I8,
                                 * A8), four bytes a texel copied raw; the TSC's compare (g3d_sampler.compare)
                                 * works on it. Not COMPONENTS ZF32: that TIC wants a Z kind (0x40) and on
                                 * kind 0x70 or pitch-linear memory traps TRAP_TEXTURE STORAGE_TYPE_MISMATCH
                                 * and samples 0 (gl-gpu gdepth, card B, 2026-11-26) */
#define G3D_TF_COUNT        18
extern const struct g3d_tex_fmt g3d_tex_fmts[G3D_TF_COUNT];

/* ------------------------------------------------------------ layout */

/* Mesa's 2D miptree (nv50_miptree.c nv50_miptree_init_layout_tiled): the
 * levels one after the other from level 0, each with the tile mode its
 * rows of blocks give (nv50_tex_choose_tile_dims), its row of blocks
 * aligned to 64 bytes, its rows to the tile's height; a cube's faces one
 * after the other in D3D's and GL's order (+X, -X, +Y, -Y, +Z, -Z), each
 * a whole chain, the face stride the chain aligned to level 0's tile
 * (layer_stride). Level l is max(1, w >> l) x max(1, h >> l) texels
 * (u_minify). */
#define G3D_TEX_MAX_LEVELS  13          /* 4096 x 4096 */
#define G3D_TEX_KIND        0x70u       /* the BO's storage type (nv50_mt_choose_storage_type: colour of 32
                                         * bits and less, DXT included; NV_G80_STORAGE_TYPE_BLOCKLINEAR) */

/* the block height (in GOBs of 4 rows, Mesa's tile_mode: 0x00 4 rows ..
 * 0x40 64 rows) that covers twice `rows` rows of blocks, at most 64 */
u32 g3d_tex_tile_mode(u32 rows);

/* the levels of a full chain of a w x h texture, down to 1 x 1, at most
 * G3D_TEX_MAX_LEVELS */
u32 g3d_tex_levels(u32 w, u32 h);

struct g3d_tex_level {
    u32 offset;         /* bytes from the start of its face */
    u32 tile_mode;      /* 0x00..0x40: blocks of 64 bytes x (4 << (tile_mode >> 4)) rows; a 3D level's
                         * also has bits 8-11: 1 << them slices a block (0x100..0x500) */
    u32 bx, by;         /* the level's size in blocks (texels when bw is 1) */
    u32 pitch;          /* bytes per row of blocks, a multiple of 64 */
    u32 rows;           /* rows of blocks it takes: by rounded up to the tile's height */
    u32 depth;          /* its slices: 1, or a 3D level's max(1, d >> l) */
    u32 slices;         /* slices it takes: depth rounded up to the tile's depth */
};
/* Level l of a w x h chain in format f: its description into *lv (when
 * not NULL) and its offset as the result. Level l's offset is the size of
 * levels 0 .. l-1, so g3d_tex_level(f, w, h, n, NULL) is the size of a
 * chain of n levels. */
u32 g3d_tex_level(const struct g3d_tex_fmt *f, u32 w, u32 h, u32 l, struct g3d_tex_level *lv);
/* bytes from one cube face to the next: the chain of nlvl levels aligned
 * to level 0's tile (256 << (tile_mode >> 4) bytes) */
u32 g3d_tex_face_stride(const struct g3d_tex_fmt *f, u32 w, u32 h, u32 nlvl);
/* the bytes a texture of nface faces (1 or 6) takes: the chain, or six
 * face strides; the client rounds up to its allocation granule */
u32 g3d_tex_size(const struct g3d_tex_fmt *f, u32 w, u32 h, u32 nlvl, u32 nface);

/* A 3D texture (Mesa's layout_3d): each level holds all its slices, the
 * levels one after the other; level l is max(1, w >> l) x max(1, h >> l) x
 * max(1, d >> l). A level's block is 64 bytes x 4 .. 16 rows x 1 .. 32
 * slices (nv50_tex_choose_tile_dims_helper with is_3d: the height stops
 * at 0x20, the depth bits are 0x100 for 2 slices .. 0x400 for more than
 * 8, 0x500 for more than 16 where the height is under 0x20); the blocks
 * lie row-major within a group of 1 << depth-bits slices, the slices of
 * a block one after the other inside it (64 bytes x its rows each), the
 * groups one after the other. The level takes pitch x rows x slices bytes
 * (rows and slices rounded up to the block's).
 *
 * On the card (gl-gpu g3d3d, 2026-11-22): a THREE_D TIC samples every
 * texel of every level of such a chain (1 x 1 x 1 to 256 x 256 x 256,
 * sizes that are no powers of two, 1-, 2- and 4-byte texels), and the 2D
 * engine (pb_nv50_2d_surface_tiled3d), M2MF (the tile mode, the depth and
 * POSITION_Z) and the CPU through a mapping (g3d_tex_block_off) write and
 * read the same bytes. docs/hw/3d.md "Layout and storage types". */

/* the tile mode of a level of `rows` rows of blocks and `depth` slices */
u32 g3d_tex_tile_mode3d(u32 rows, u32 depth);
/* the levels of a full chain of a w x h x d texture, down to 1 x 1 x 1,
 * at most G3D_TEX_MAX_LEVELS */
u32 g3d_tex_levels3d(u32 w, u32 h, u32 d);
/* Level l of a w x h x d chain in format f, as g3d_tex_level: its
 * description into *lv (when not NULL), its offset from the texture's
 * start as the result; g3d_tex_level3d(f, w, h, d, n, NULL) is the size
 * of a chain of n levels. */
u32 g3d_tex_level3d(const struct g3d_tex_fmt *f, u32 w, u32 h, u32 d, u32 l, struct g3d_tex_level *lv);
/* the bytes a 3D chain of nlvl levels takes */
u32 g3d_tex_size3d(const struct g3d_tex_fmt *f, u32 w, u32 h, u32 d, u32 nlvl);
/* Mesa's nv50_mt_zslice_offset: where slice z of a 3D level starts, in
 * bytes from the level's start. The slice is not contiguous there: its
 * blocks follow each other at the 3D block's stride, which a surface or
 * an M2MF copy reaches with the level's tile mode and depth. */
u32 g3d_tex_zslice(const struct g3d_tex_level *lv, u32 z);
/* where block (x, y) of slice z of a level lies, in bytes from the
 * level's start (bpb: the format's bytes a block); for a 2D level z is 0.
 * For CPU access to a mapped texture and for the tests. */
u32 g3d_tex_block_off(const struct g3d_tex_level *lv, u32 bpb, u32 x, u32 y, u32 z);

/* ------------------------------------------------------------ TIC entries */

#define G3D_TEX_2D      0u      /* TWO_D, normalised coordinates */
#define G3D_TEX_CUBE    1u      /* CUBEMAP: six faces at the face stride, normalised direction */
#define G3D_TEX_RECT    2u      /* TWO_D_NO_MIPMAP with texel coordinates (Mesa's PIPE_TEXTURE_RECT
                                 * and its blitter's NV50_TEXVIEW_SCALED_COORDS): one level */
#define G3D_TEX_3D      3u      /* THREE_D: a g3d_tex_level3d chain, normalised s, t, r; the sampler's
                                 * wrap_p addresses r */

struct g3d_tic {
    u32 tic0;           /* word 0: g3d_tex_fmts[].tic0, or the client's own (G3D_TIC0) */
    gpu_addr addr;      /* face 0, level 0 (40 bits) */
    u32 target;         /* G3D_TEX_* */
    u32 tile_mode;      /* level 0's (g3d_tex_level; g3d_tex_level3d: with its depth bits) */
    u32 width, height;  /* level 0, in texels */
    u32 depth;          /* level 0's slices; read for G3D_TEX_3D only */
    u32 levels;         /* 1..G3D_TEX_MAX_LEVELS: levels 0..levels-1 are sampled */
};
/* The eight words of a block-linear texture's TIC entry, written to e[0]
 * .. e[7] in that order (the client's table, or a buffer): Mesa's
 * nv50_create_texture_view for a class above NV50_3D, one 2D layer, one
 * cube (depth 6 / 6) or a 3D texture (its depth, the tile mode's depth
 * bits), levels 0..levels-1, no sRGB, border colour from
 * the sampler. The client writes an entry only while no queued work reads
 * it and flushes the TIC cache before the draw that uses it. */
void g3d_tic_entry(u32 *e, const struct g3d_tic *t);

/* ------------------------------------------------------------ TSC entries */

/* Address modes (NV_G80_TSC_WRAP_*, the hardware's numbers) and what
 * each API's modes are: */
#define G3D_WRAP_REPEAT       0u   /* WRAP: D3DTADDRESS_WRAP, GL_REPEAT */
#define G3D_WRAP_MIRROR       1u   /* MIRROR: D3DTADDRESS_MIRROR, GL_MIRRORED_REPEAT */
#define G3D_WRAP_EDGE         2u   /* CLAMP_TO_EDGE: D3DTADDRESS_CLAMP, GL_CLAMP_TO_EDGE, and GL_CLAMP
                                    * by default (the plan's decision D3) */
#define G3D_WRAP_BORDER       3u   /* BORDER: D3DTADDRESS_BORDER, GL_CLAMP_TO_BORDER */
#define G3D_WRAP_CLAMP_GL     4u   /* CLAMP_OGL: GL_CLAMP to GL 1.1's letter, the border blended in at the
                                    * edge (Mesa's PIPE_TEX_WRAP_CLAMP; GlClampSpec 1; as GL says on the
                                    * card, gl-gpu tex/wrap, 2026-11-15) */
#define G3D_WRAP_MIRROR_ONCE  5u   /* MIRROR_ONCE_CLAMP_TO_EDGE: D3DTADDRESS_MIRRORONCE */

#define G3D_FILTER_NEAREST    0u   /* D3DTEXF_POINT, GL_NEAREST */
#define G3D_FILTER_LINEAR     1u   /* LINEAR, and D3D's ANISOTROPIC (max_aniso does the rest) */
#define G3D_MIP_NONE          0u   /* only the base level: D3DTEXF_NONE, GL_NEAREST / GL_LINEAR */
#define G3D_MIP_NEAREST       1u   /* the nearest level: GL_*_MIPMAP_NEAREST */
#define G3D_MIP_LINEAR        2u   /* between the two nearest: GL_*_MIPMAP_LINEAR */

/* flags */
#define G3D_SAMPLER_CUBE      1u   /* the texture is a cube map: every axis clamps to the edge whatever
                                    * the wraps say. Cube maps filter within a face, and with WRAP the
                                    * card's linear filter pulls in the same face's opposite edge
                                    * (docs/hw/3d.md "Cube maps", 2026-11-15) */

/* A sampler, as nv50_sampler_state_create takes it. The texture
 * environment (what the stage does with the texel) is not part of it;
 * nor is a policy such as the driver's forced anisotropy (the client
 * raises max_aniso). */
struct g3d_sampler {
    u32 wrap_u, wrap_v, wrap_p;     /* G3D_WRAP_* for s, t, r */
    u32 mag, min;                   /* G3D_FILTER_* */
    u32 mip;                        /* G3D_MIP_* */
    u32 max_aniso;                  /* 0 or 1: none; 2..16 (encoded as Mesa does: 3 as 2, 5..7 as 4 ..) */
    float lod_bias;                 /* added to the LOD: clamped to [-16, 15], NaN as 0 */
    float min_lod, max_lod;         /* the LOD range: each clamped to [0, 15], NaN as 0. D3D's MAXMIPLEVEL
                                     * is min_lod; GL 1.1 has 0 and 15 (GL_TEXTURE_MIN/MAX_LOD are 1.2) */
    float border[4];                /* R, G, B, A in [0, 1] (for G3D_WRAP_BORDER, CLAMP_GL). On a depth
                                     * texture put the border depth (GL's border R) in all four: the
                                     * card takes the component at the first output channel that reads
                                     * R, x under luminance and intensity, w under alpha
                                     * (docs/hw/3d.md "Depth compare") */
    u32 flags;                      /* G3D_SAMPLER_* */
    u32 compare;                    /* 0: none. Else the depth compare's function as GL numbers it,
                                     * GL_NEVER (0x200) .. GL_ALWAYS (0x207), GL 1.4's GL_LEQUAL and
                                     * GL_GEQUAL among them: the reference (one more TEX argument,
                                     * shader/ir/ir.h IR_INSTF_TEX_SHADOW) against each depth texel.
                                     * Only on a depth texture (G3D_TF_Z32F); Mesa: "must be
                                     * deactivated for non-shadow textures" */
};
/* The eight words of the sampler's TSC entry into k[0] .. k[7]: Mesa's
 * nv50_sampler_state_create for G80-class hardware, its depth compare
 * (word 0 bit 9 and the function in bits 10-12, nvgl_comparison_op's GL
 * number & 7), the sRGB border bytes 0 (no sRGB textures). */
void g3d_tsc_entry(u32 *k, const struct g3d_sampler *s);

#endif
