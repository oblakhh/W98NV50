/* SPDX-License-Identifier: MIT */
/*
 * tex.c - textures (GL 1.1 3.8; docs/history/plans/opengl-plan.md 4.5, step
 * G5): texture objects by name, their images and parameters, the texture
 * environment, the uploads, and the TIC/TSC entries a draw binds.
 *
 * Objects. A context has its default texture (name 0) and a namespace of
 * named objects, which DrvShareLists lets several contexts share
 * (gl_drv_share). Names are the application's own numbers (none of the
 * plan's first games calls glGenTextures): a hash table from name to
 * object. glGenTextures reserves names; an object exists from its first
 * glBindTexture (glIsTexture). An object lives while its name or a unit
 * of some context holds it (refs).
 *
 * Storage. glTexImage2D of level 0 allocates the whole chain for that
 * size in Mesa's 2D miptree layout (pushbuf/g3d_tex: levels one after the
 * other, each with its tile mode; kind 0x70), so the levels given later
 * go into it at their offsets. What a texel is stored as follows the base
 * internal format (table 3.15), whatever resolution was asked, which GL
 * allows: RGBA and RGB as four bytes (G3D_TF_RGBA8, G3D_TF_RGBX8: RGB's
 * alpha reads one), luminance, alpha and intensity as one byte and
 * luminance-alpha as two, sampled through the TIC's swizzles as Mesa's
 * nv50_formats.c rows L8_UNORM, A8_UNORM, I8_UNORM and L8A8_UNORM
 * describe them. The S3TC formats (texcomp.c) are stored as their 4x4
 * blocks of 8 or 16 bytes (G3D_TF_DXT1_RGB, _DXT1, _DXT3, _DXT5): the same
 * layout with a block for a texel (g3d_tex_level's bw 4; a level of 1 or 2
 * texels is one block), uploaded and read back as rows of blocks, each
 * block 2 or 4 RAW32 pixels of the 2D engine's copy (gl-gpu gdxt, the
 * plan's T4 and T5); an image given uncompressed is made RGBA rows by
 * the pixel core as for any storage and encoded into blocks (upload,
 * texcomp.c gl_tc_put_rgba). A level whose size does not follow the
 * chain's level 0 is recorded (it makes the texture incomplete, as GL
 * says) but has no place in the chain; re-specifying level 0 with another size or texel
 * size makes a new chain and drops the other levels from it (logged once
 * a texture): they must be given again, which the plan's games do anyway.
 *
 * Uploads. The texels are converted by the CPU (unpack alignment, every
 * GL 1.1 data type of the colour formats) into rows of the stored format
 * in the vertex ring, and the 2D engine copies them raw (source and
 * destination of the same format: no conversion) into the block-linear
 * level, on the channel in order with the draws: after GRAPH_SERIALIZE,
 * so an earlier draw has read the old texels, and before the texture
 * cache invalidation that the next textured draw sends (g3d_tex_flush).
 * As the HAL's texture.c does for its DirectDraw levels.
 *
 * Entries. TIC entries are a cache over the 2048 of the table: an object
 * gets one when a draw first samples it, and the clock hand takes the
 * next entry no queued work can read (its batch kicked and that kick's
 * fence passed), idling the channel only if none is left. TSC entries are
 * a cache of the sampler words, as the HAL's sampler(): reset as a whole
 * after an idle wait when full. The CPU writes both tables only where no
 * queued work reads; the draw that follows flushes the caches.
 *
 * Completeness (3.8.9): level 0 defined and in the chain; with a
 * mipmapping minification filter every level down to 1 x 1 defined, of
 * the size level 0 implies, of level 0's base format and storage, in the
 * chain. An incomplete texture samples as if its unit were off (3.8.10):
 * the fragment keeps its colour (gl_tex_validate, ffmap.c).
 *
 * Cube maps (GL_ARB_texture_cube_map, step G21, while caps.c has the
 * extension): an object bound to GL_TEXTURE_CUBE_MAP_ARB has six faces'
 * images (glTexImage2D of the six face targets, square, at most
 * GL_CUBE_MAX), one allocation of six chains in Mesa's cube layout (the
 * faces one face stride apart, g3d_tex_face_stride; level 0 of any face
 * decides the size), a TIC entry of target CUBE and a sampler that clamps
 * s and t to the face's edge (docs/hw/3d.md "Cube maps": the card filters
 * within a face), or under GL_CLAMP_TO_BORDER to its border. Each unit
 * has its cube map binding beside its 2D one and its GL_TEXTURE_CUBE_MAP_ARB enable, which wins
 * over GL_TEXTURE_2D; a cube map is complete when its six faces' level 0
 * are defined, square, of one size and storage, and with a mipmapping
 * filter each face's chain is (the extension's cube completeness).
 * GL_PROXY_TEXTURE_CUBE_MAP_ARB has one set of proxy levels for every
 * face (GL 1.3 3.8.1): a square level up to GL_CUBE_MAX is recorded, a
 * larger one or one that is not square zeroed (GL_INVALID_VALUE is the
 * faces' error for a level that is not square, not the proxy's).
 *
 * 1D textures (docs/history/plans/gl11-plan.md WP4): a binding a unit and a
 * default object for GL_TEXTURE_1D, stored as a 2D chain of height 1 and
 * sampled as a 2D texture with t clamped to the edge (the one row); the
 * enables go cube map, 2D, 1D. Proxies (GL_PROXY_TEXTURE_1D/2D) record a
 * level the chain could hold, or zero it. Borders (E4): border 1 is
 * accepted, the interior stored, the border texels dropped; the sizes and
 * GL_TEXTURE_BORDER keep the border (logged once a context). Priorities
 * are kept; every texture is resident (VRAM only).
 *
 * 3D textures (GL 1.2 3.8.1, 3.8.2; GL_EXT_texture3D's row reaches the
 * same code: gl_has_tex3d; docs/history/plans/gl13-plan.md WP3): a binding a unit
 * and a default object for GL_TEXTURE_3D, one chain in Mesa's 3D layout
 * (g3d_tex_level3d: each level holds its max(1, d >> l) slices, the levels
 * one after the other; sizes 2^n (+ 2 border) up to GL_3D_MAX in each
 * direction, a chain at most GL_3D_BYTES), a TIC entry of type THREE_D and
 * GL_TEXTURE_WRAP_R as the sampler's wrap on r. A slice is uploaded as a
 * 2D level's rows are, into the 2D engine's destination at the slice's
 * offset (g3d_tex_zslice, the level's tile mode and depth: gl-gpu g3d3d,
 * 2026-11-22); a 3D image's slices are read by the unpack state's image
 * height and skip images (gl_px_row3). The enables go cube map, 3D, 2D,
 * 1D (1.3 3.8.15); completeness is 3.8.10's with the depth halving like
 * the width and height (the chain's sizes). Borders (X2): as E4. A 3D
 * texture of depth 1 is a 3D chain, not a 2D one.
 *
 * Border clamp (GL 1.3 3.8.5, 3.8.7; GL_ARB_texture_border_clamp's row
 * reaches the same code: gl_has_border_clamp; docs/history/plans/gl13-plan.md
 * WP7): GL_CLAMP_TO_BORDER on s, t and a 3D texture's r is the sampler's
 * BORDER, a cube map's s and t too (the card applies it at each face's
 * edges, as 3.8.6 has the face's coordinates wrapped); the TSC entry holds
 * the border colour as the base format makes it (border_hw, tables 3.15 and
 * 3.21), for GL_CLAMP under GlClampSpec as well. Dot3 (GL 1.3 3.8.12;
 * GL_ARB_texture_env_dot3's row: gl_has_dot3): GL_DOT3_RGB and
 * GL_DOT3_RGBA as GL_COMBINE_RGB's functions (gl_tex_combine_stage).
 *
 * GL 1.4's texture state (docs/history/plans/gl14-plan.md WP2): GL_MIRRORED_REPEAT
 * (3.8.7; the ARB and IBM rows: gl_has_mirror) on s, t and r as the
 * sampler's MIRROR, a cube map's faces to their edge as for every wrap but
 * the border; GL_TEXTUREn as a source under GL_COMBINE (3.8.13;
 * GL_ARB_texture_env_crossbar: gl_has_crossbar), as combine4 has it: unit
 * n's texture at unit n's coordinates (the generators' FF_TA_GL_TEX0 + n),
 * a unit that is off or incomplete read as (0, 0, 0, 1) (the plan's D14;
 * 3.8.13 leaves it undefined); the object's GL_TEXTURE_LOD_BIAS (3.8.8,
 * version 14 only: no extension has it) added to the unit's and the sum
 * clamped to GL_MAX_TEXTURE_LOD_BIAS in the sampler (tsc_of). The
 * object's GL_GENERATE_MIPMAP (3.8.4; GL_SGIS_generate_mipmap's row:
 * gl_has_genmip): after an image of its base level (gl_tex_image, with the
 * client's image for the CPU's path) and a sub-image (gl_tex_subimage)
 * genmip.c generates the levels below it (docs/history/plans/gl14-plan.md WP6).
 *
 * GL 1.4's depth textures (3.8.1, 3.8.5, 3.8.14; GL_ARB_depth_texture's
 * and GL_SGIX_depth_texture's rows: gl_has_depth_tex; GL_ARB_shadow's:
 * gl_has_shadow; docs/history/plans/gl14-plan.md WP7): GL_DEPTH_COMPONENT and its
 * 16, 24 and 32 (the SGIX names are the same values) as the base format
 * GL_DEPTH_COMPONENT on 1D and 2D targets and their proxies only (any other
 * target GL_INVALID_OPERATION, 3.8.1), from GL_DEPTH_COMPONENT data only
 * and the other bases from colour data only (GL_INVALID_OPERATION both
 * ways); stored as 32-bit floats whatever resolution is asked (D7:
 * GL_TH_Z32F, pushbuf's G3D_TF_Z32F, R32_FLOAT in kind 0x70, four bytes a
 * texel copied raw), the client's depths through the pixel core's depth
 * unpack (table 2.6's conversion, GL_DEPTH_SCALE and _BIAS, clamped to [0,
 * 1]: 3.8.1's "processed exactly as for DrawPixels"). GL_DEPTH_TEXTURE_MODE
 * (3.8.5: luminance, intensity, alpha) is the TIC's swizzle (Mesa's
 * L32_FLOAT, I32_FLOAT and A32_FLOAT rows: R R R ONE, R R R R, ZERO ZERO
 * ZERO R; docs/hw/3d.md "Depth compare": the swizzle applies to the
 * compare's result too), and the texture environment takes the texture as
 * a texture of that base format (unit_base; table 3.22's rows). The border
 * colour's R is the border depth, in all four components of the TSC's
 * border (pushbuf/g3d_tex.h: the card takes the component at the first
 * output channel that reads R). GL_TEXTURE_COMPARE_MODE and
 * GL_TEXTURE_COMPARE_FUNC (3.8.14; D8: GL_LEQUAL and GL_GEQUAL only), and
 * GL_SGIX_shadow's GL_TEXTURE_COMPARE_SGIX and
 * GL_TEXTURE_COMPARE_OPERATOR_SGIX as other names of the same two fields
 * (gl_has_sgix_shadow: GL_TEXTURE_LEQUAL_R_SGIX is GL_LEQUAL, "R <=
 * texture" as GL_ARB_shadow's issue 2 reads the hardware), are kept on
 * every target and take effect on a depth texture alone: its unit
 * compares (unit_shadow) where the texture is complete, the compare is
 * the sampler's (tsc_of: the TSC's compare with the function; D10) and
 * the stage's lookup carries the reference (ffmap.c: ff_tss.shadow, r in
 * the vertex program's output; the generator saturates r, D11), the two
 * always together, from the same predicate. On any other texture
 * comparison is bypassed (3.8.14: "the texture unit operates in the normal
 * manner").
 *
 * glTexImage1D, glTexSubImage1D, glCopyTex*, glGetTexImage,
 * glGetTexLevelParameter, glTexImage3D, glTexSubImage3D and
 * glCopyTexSubImage3D are teximage.c's, over tex_int.h.
 */
#include "tex_int.h"
#include "pb_nv50.h"
#include "hw/nv50_3d.h"
#include "hw/nv50_defs.h"
#include "nv50_classes.h"

#define S3D NV50_SUBCH_3D
#define BAND (1u << 20)                 /* texel bytes a ring allocation carries */
#define GL_3D_BYTES (256u << 20)        /* the most a 3D texture's chain may take (a proxy beyond it is zeroed) */

/* ------------------------------------------------------------ formats */

/* Mesa's nv50_formats.c rows for the one- and two-byte formats: L8_UNORM
 * (R8, R R R ONE_FLOAT), A8_UNORM (R8, ZERO ZERO ZERO R), I8_UNORM (R8,
 * R R R R), L8A8_UNORM (G8R8, R R R G: luminance in byte 0, alpha in byte
 * 1). Their rows are copied raw by the 2D engine as R8_UNORM (the format
 * of 8-bpp desktops, hal32/blt.c) and as B5G6R5 (the HAL's RAW16). */
static const struct g3d_tex_fmt own_fmts[4] = {
    { G3D_TIC0(R8, UNORM, UNORM, UNORM, UNORM, R, R, R, ONE_FLOAT), 1, 1, NV_G80_SURFACE_FORMAT_R8_UNORM, 1 },
    { G3D_TIC0(R8, UNORM, UNORM, UNORM, UNORM, ZERO, ZERO, ZERO, R), 1, 1, NV_G80_SURFACE_FORMAT_R8_UNORM, 1 },
    { G3D_TIC0(R8, UNORM, UNORM, UNORM, UNORM, R, R, R, R), 1, 1, NV_G80_SURFACE_FORMAT_R8_UNORM, 1 },
    { G3D_TIC0(G8R8, UNORM, UNORM, UNORM, UNORM, R, R, R, G), 1, 2, NV_G80_SURFACE_FORMAT_B5G6R5_UNORM, 2 },
};

/* GL 1.4's depth texture under GL_DEPTH_TEXTURE_MODE GL_INTENSITY and
 * GL_ALPHA (3.8.5): G3D_TF_Z32F's R32 FLOAT with Mesa's I32_FLOAT (R R R R)
 * and A32_FLOAT (ZERO ZERO ZERO R) swizzles; GL_LUMINANCE is G3D_TF_Z32F's
 * own R R R ONE_FLOAT (L32_FLOAT). The layout and the raw copy are
 * G3D_TF_Z32F's (gl_tex_fmt; RAW32 as pushbuf/g3d_tex.c names its four
 * bytes a texel copied as one BGRA8 pixel) */
#define RAW32 NV_G80_SURFACE_FORMAT_BGRA8_UNORM, 4
static const struct g3d_tex_fmt depth_fmts[2] = {
    { G3D_TIC0(R32, FLOAT, FLOAT, FLOAT, FLOAT, R, R, R, R), 1, 4, RAW32 },
    { G3D_TIC0(R32, FLOAT, FLOAT, FLOAT, FLOAT, ZERO, ZERO, ZERO, R), 1, 4, RAW32 },
};
#undef RAW32

const struct g3d_tex_fmt *gl_tex_fmt(u32 th)
{
    switch (th) {
    case GL_TH_RGBA8: return &g3d_tex_fmts[G3D_TF_RGBA8];
    case GL_TH_RGBX8: return &g3d_tex_fmts[G3D_TF_RGBX8];
    case GL_TH_L8: return &own_fmts[0];
    case GL_TH_A8: return &own_fmts[1];
    case GL_TH_I8: return &own_fmts[2];
    case GL_TH_DXT1_RGB: return &g3d_tex_fmts[G3D_TF_DXT1_RGB];
    case GL_TH_DXT1: return &g3d_tex_fmts[G3D_TF_DXT1];
    case GL_TH_DXT3: return &g3d_tex_fmts[G3D_TF_DXT3];
    case GL_TH_DXT5: return &g3d_tex_fmts[G3D_TF_DXT5];
    case GL_TH_Z32F: return &g3d_tex_fmts[G3D_TF_Z32F];
    default: return &own_fmts[3];
    }
}

/* the format t's TIC entry names: its chain's, a depth texture's by its
 * GL_DEPTH_TEXTURE_MODE (3.8.5) */
static const struct g3d_tex_fmt *tic_fmt(const struct gl_texobj *t)
{
    if (t->chain_hw == GL_TH_Z32F) {
        if (t->depth_mode == GL_INTENSITY) return &depth_fmts[0];
        if (t->depth_mode == GL_ALPHA) return &depth_fmts[1];
    }
    return gl_tex_fmt(t->chain_hw);
}

static u32 th_of(u32 base)
{
    switch (base) {
    case GL_BASE_ALPHA: return GL_TH_A8;
    case GL_BASE_LUMINANCE: return GL_TH_L8;
    case GL_BASE_LUMINANCE_ALPHA: return GL_TH_LA8;
    case GL_BASE_INTENSITY: return GL_TH_I8;
    case GL_BASE_RGB: return GL_TH_RGBX8;
    case GL_BASE_DEPTH: return GL_TH_Z32F;
    default: return GL_TH_RGBA8;
    }
}

/* table 3.16: the base format of an internal format, 0 if it is none
 * (and, while GL 1.3 is in force, table 3.18's six generic compressed
 * formats and the specific ones in force: their base formats; while GL
 * 1.4's depth textures are, GL_DEPTH_COMPONENT and its three sized
 * formats, table 3.16's D rows, the SGIX names the same values) */
u32 gl_tex_base_of(GLint f)
{
    switch (f) {
    case GL_DEPTH_COMPONENT: case GL_DEPTH_COMPONENT16: case GL_DEPTH_COMPONENT24: case GL_DEPTH_COMPONENT32:
        return gl_has_depth_tex() ? GL_BASE_DEPTH : GL_BASE_NONE;
    case GL_ALPHA: case GL_ALPHA4: case GL_ALPHA8: case GL_ALPHA12: case GL_ALPHA16:
        return GL_BASE_ALPHA;
    case 1: case GL_LUMINANCE: case GL_LUMINANCE4: case GL_LUMINANCE8: case GL_LUMINANCE12: case GL_LUMINANCE16:
        return GL_BASE_LUMINANCE;
    case 2: case GL_LUMINANCE_ALPHA: case GL_LUMINANCE4_ALPHA4: case GL_LUMINANCE6_ALPHA2: case GL_LUMINANCE8_ALPHA8:
    case GL_LUMINANCE12_ALPHA4: case GL_LUMINANCE12_ALPHA12: case GL_LUMINANCE16_ALPHA16:
        return GL_BASE_LUMINANCE_ALPHA;
    case GL_INTENSITY: case GL_INTENSITY4: case GL_INTENSITY8: case GL_INTENSITY12: case GL_INTENSITY16:
        return GL_BASE_INTENSITY;
    case 3: case GL_RGB: case GL_R3_G3_B2: case GL_RGB4: case GL_RGB5: case GL_RGB8: case GL_RGB10: case GL_RGB12:
    case GL_RGB16:
        return GL_BASE_RGB;
    case 4: case GL_RGBA: case GL_RGBA2: case GL_RGBA4: case GL_RGB5_A1: case GL_RGBA8: case GL_RGB10_A2:
    case GL_RGBA12: case GL_RGBA16:
        return GL_BASE_RGBA;
    /* GL_EXT_paletted_texture's six (pal.c): indices, stored at 8 bits (G2) */
    case GL_COLOR_INDEX1_EXT: case GL_COLOR_INDEX2_EXT: case GL_COLOR_INDEX4_EXT: case GL_COLOR_INDEX8_EXT:
    case GL_COLOR_INDEX12_EXT: case GL_COLOR_INDEX16_EXT:
        return gl_has_paltex() ? GL_BASE_INDEX : GL_BASE_NONE;
    }
    return gl_tc_base(f);               /* GL 1.3's compressed formats (tables 3.17, 3.18; texcomp.c) */
}

/* the components of a pixel of client format f (3.6.3; GL_EXT_bgra's two
 * with B first), 0: not a colour format */
static u32 ncomp(GLenum f)
{
    switch (f) {
    case GL_RED: case GL_GREEN: case GL_BLUE: case GL_ALPHA: case GL_LUMINANCE: return 1;
    case GL_LUMINANCE_ALPHA: return 2;
    case GL_RGB: case GL_BGR_EXT: return 3;
    case GL_RGBA: case GL_BGRA_EXT: return 4;
    }
    return 0;
}

static u32 esize(GLenum type)
{
    switch (type) {
    case GL_UNSIGNED_BYTE: case GL_BYTE: return 1;
    case GL_UNSIGNED_SHORT: case GL_SHORT: return 2;
    case GL_UNSIGNED_INT: case GL_INT: case GL_FLOAT: return 4;
    }
    return 0;
}

/* format and type of a texture image (3.8.1: the colour formats and
 * GL_COLOR_INDEX, whose indices become RGBA through the I_TO_R/G/B/A maps,
 * 3.6.3; GL 1.4's GL_DEPTH_COMPONENT while its depth textures are in
 * force; GL_BITMAP only with GL_COLOR_INDEX; GL 1.2's packed types with
 * the formats of their fields, 1.2.1 3.6.4 table 3.8): GL_NO_ERROR, or
 * the error */
static GLenum check_format(struct gl_context *c, GLenum format, GLenum type)
{
    (void)c;
    if (format != GL_COLOR_INDEX && !ncomp(format) && !(format == GL_DEPTH_COMPONENT && gl_has_depth_tex()))
        return GL_INVALID_ENUM;
    if ((format == GL_BGR_EXT || format == GL_BGRA_EXT) && !gl_has_bgra()) return GL_INVALID_ENUM;
    if (type == GL_BITMAP) return format == GL_COLOR_INDEX ? GL_NO_ERROR : GL_INVALID_ENUM;
    if (!esize(type) && !gl_px_packed(type)) return GL_INVALID_ENUM;
    return gl_px_type_error(format, type);
}

/* GL 1.4 3.8.1: a depth texture takes GL_DEPTH_COMPONENT data and every
 * other base format colour data (GL_COLOR_INDEX among them);
 * GL_INVALID_OPERATION both ways, also for glTexSubImage (3.8.2) */
static int pairing_ok(struct gl_context *c, u32 base, GLenum format)
{
    if ((base == GL_BASE_DEPTH) == (format == GL_DEPTH_COMPONENT)) return 1;
    gl_error_why(c, GL_INVALID_OPERATION, "texture image: format %x with %s internal format", format,
                 base == GL_BASE_DEPTH ? "a depth" : "a colour");
    return 0;
}

/* ------------------------------------------------------------ texel conversion */

/* component k of pixel element p (3.6.3, table 2.6), as a byte of [0, 1] */
static GLubyte comp(GLenum type, const u8 *p)
{
    GLfloat f;
    switch (type) {
    case GL_UNSIGNED_BYTE: return *p;
    case GL_BYTE: f = GL_NB(*(const GLbyte *)p); break;
    case GL_UNSIGNED_SHORT: { GLushort v; memcpy(&v, p, 2); f = GL_NUS(v); break; }
    case GL_SHORT: { GLshort v; memcpy(&v, p, 2); f = GL_NS(v); break; }
    case GL_UNSIGNED_INT: { GLuint v; memcpy(&v, p, 4); f = GL_NUI(v); break; }
    case GL_INT: { GLint v; memcpy(&v, p, 4); f = GL_NI(v); break; }
    default: memcpy(&f, p, 4); break;
    }
    return gl_ubyte(f);                 /* the final conversion clamps to [0, 1] */
}

/* one source pixel as R, G, B, A (3.6.3: luminance into R, G and B; the
 * components a format lacks 0, alpha 1) */
static void pixel_rgba(GLenum format, GLenum type, const u8 *p, GLubyte o[4])
{
    u32 e = esize(type);
    o[0] = o[1] = o[2] = 0;
    o[3] = 255;
    switch (format) {
    case GL_RED: o[0] = comp(type, p); break;
    case GL_GREEN: o[1] = comp(type, p); break;
    case GL_BLUE: o[2] = comp(type, p); break;
    case GL_ALPHA: o[3] = comp(type, p); break;
    case GL_LUMINANCE: o[0] = o[1] = o[2] = comp(type, p); break;
    case GL_LUMINANCE_ALPHA: o[0] = o[1] = o[2] = comp(type, p); o[3] = comp(type, p + e); break;
    case GL_RGB: o[0] = comp(type, p); o[1] = comp(type, p + e); o[2] = comp(type, p + 2 * e); break;
    case GL_BGR_EXT: o[2] = comp(type, p); o[1] = comp(type, p + e); o[0] = comp(type, p + 2 * e); break;
    case GL_BGRA_EXT: o[2] = comp(type, p); o[1] = comp(type, p + e); o[0] = comp(type, p + 2 * e); o[3] = comp(type, p + 3 * e); break;
    default: o[0] = comp(type, p); o[1] = comp(type, p + e); o[2] = comp(type, p + 2 * e); o[3] = comp(type, p + 3 * e); break;
    }
}

/* a row of w source pixels into w texels of storage th (table 3.15: L and
 * I from R, A from A) */
static void convert_row(u32 th, GLenum format, GLenum type, const u8 *src, u8 *dst, u32 w)
{
    u32 i, ps = ncomp(format) * esize(type);
    if (type == GL_UNSIGNED_BYTE) {     /* the games' data: the plain cases first */
        if (th == GL_TH_RGBA8 && format == GL_RGBA) { memcpy(dst, src, w * 4); return; }
        if (th == GL_TH_RGBX8 && format == GL_RGB) {
            for (i = 0; i < w; i++, src += 3, dst += 4) { dst[0] = src[0]; dst[1] = src[1]; dst[2] = src[2]; dst[3] = 255; }
            return;
        }
        if (th == GL_TH_RGBX8 && format == GL_RGBA) {
            for (i = 0; i < w; i++, src += 4, dst += 4) { dst[0] = src[0]; dst[1] = src[1]; dst[2] = src[2]; dst[3] = 255; }
            return;
        }
        if (th == GL_TH_RGBA8 && format == GL_BGRA_EXT) {     /* Direct3D's A8R8G8B8 byte order */
            for (i = 0; i < w; i++, src += 4, dst += 4) { dst[0] = src[2]; dst[1] = src[1]; dst[2] = src[0]; dst[3] = src[3]; }
            return;
        }
        if (th == GL_TH_RGBX8 && (format == GL_BGRA_EXT || format == GL_BGR_EXT)) {
            u32 n = format == GL_BGR_EXT ? 3 : 4;
            for (i = 0; i < w; i++, src += n, dst += 4) { dst[0] = src[2]; dst[1] = src[1]; dst[2] = src[0]; dst[3] = 255; }
            return;
        }
        if ((th == GL_TH_L8 || th == GL_TH_I8) && format == GL_LUMINANCE) { memcpy(dst, src, w); return; }
        if (th == GL_TH_A8 && format == GL_ALPHA) { memcpy(dst, src, w); return; }
        if (th == GL_TH_LA8 && format == GL_LUMINANCE_ALPHA) { memcpy(dst, src, w * 2); return; }
    }
    for (i = 0; i < w; i++, src += ps) {
        GLubyte px[4];
        pixel_rgba(format, type, src, px);
        switch (th) {
        case GL_TH_RGBA8: memcpy(dst, px, 4); dst += 4; break;
        case GL_TH_RGBX8: dst[0] = px[0]; dst[1] = px[1]; dst[2] = px[2]; dst[3] = 255; dst += 4; break;
        case GL_TH_L8: case GL_TH_I8: *dst++ = px[0]; break;
        case GL_TH_A8: *dst++ = px[3]; break;
        default: dst[0] = px[0]; dst[1] = px[3]; dst += 2; break;
        }
    }
}

void gl_tex_rgba_to_stored(u32 th, const u8 *rgba, u8 *dst, u32 w)
{
    convert_row(th, GL_RGBA, GL_UNSIGNED_BYTE, rgba, dst, w);
}

void gl_tex_stored_to_rgba(u32 th, u32 base, const u8 *src, u8 *o, u32 w)
{
    u32 i;
    for (i = 0; i < w; i++, o += 4) {
        switch (th) {
        case GL_TH_RGBA8: o[0] = src[0]; o[1] = src[1]; o[2] = src[2]; o[3] = src[3]; src += 4; break;
        case GL_TH_RGBX8: o[0] = src[0]; o[1] = src[1]; o[2] = src[2]; o[3] = 255; src += 4; break;
        case GL_TH_A8: o[0] = o[1] = o[2] = 0; o[3] = *src++; break;
        case GL_TH_L8: case GL_TH_I8: o[0] = *src++; o[1] = o[2] = 0; o[3] = 255; break;
        case GL_TH_Z32F: {              /* (not reached: a colour format of a depth level is GL_INVALID_OPERATION,
                                         * GL_DEPTH_COMPONENT reads the floats: teximage.c, D9) */
            GLfloat z;
            memcpy(&z, src, 4);
            o[0] = gl_ubyte(z);
            o[1] = o[2] = 0;
            o[3] = 255;
            src += 4;
            break;
        }
        default: o[0] = src[0]; o[1] = o[2] = 0; o[3] = src[1]; src += 2; break;     /* LA8 */
        }
    }
    (void)base;                         /* the storage is the base format's (th_of) */
}

/* ------------------------------------------------------------ deferred frees */

void gl_tex_defer_free(struct gl_bo *bo, u32 batch)
{
    struct gl_dfree *d;
    if (!bo->handle) return;
    /* never used (batch 0), or used only by work that is done: at once */
    if (gl_scr.lost || !gl_scr.pb || !batch ||
        (batch != gl_scr.batch && (!gl_scr.last_seq || gl_scr.os.passed(gl_scr.os.ctx, gl_scr.last_seq)))) {
        gl_scr.os.bo_free(gl_scr.os.ctx, bo);
        memset(bo, 0, sizeof *bo);
        return;
    }
    if (gl_scr.ndfree == gl_scr.capdfree) {
        u32 cap = gl_scr.capdfree ? gl_scr.capdfree * 2 : 64;
        struct gl_dfree *n = (struct gl_dfree *)gl_alloc(cap * sizeof *n);
        if (!n) {                       /* no memory for the list: wait for the GPU instead */
            gl_idle();
            gl_scr.os.bo_free(gl_scr.os.ctx, bo);
            memset(bo, 0, sizeof *bo);
            return;
        }
        if (gl_scr.ndfree) memcpy(n, gl_scr.dfree, gl_scr.ndfree * sizeof *n);
        gl_free(gl_scr.dfree);
        gl_scr.dfree = n;
        gl_scr.capdfree = cap;
    }
    d = &gl_scr.dfree[gl_scr.ndfree++];
    d->bo = *bo;
    /* used by the batch being written: the next kick's fence (gl_tex_kicked);
     * else the last kick's, which comes after every earlier batch */
    d->seq = batch == gl_scr.batch ? 0 : gl_scr.last_seq;
    memset(bo, 0, sizeof *bo);
}

void gl_tex_reap(void)
{
    u32 i, n = 0;
    for (i = 0; i < gl_scr.ndfree; i++) {
        struct gl_dfree *d = &gl_scr.dfree[i];
        if (gl_scr.lost || (d->seq && gl_scr.os.passed(gl_scr.os.ctx, d->seq))) {
            gl_scr.os.bo_free(gl_scr.os.ctx, &d->bo);
            continue;
        }
        gl_scr.dfree[n++] = *d;
    }
    gl_scr.ndfree = n;
}

void gl_tex_kicked(u32 seq)
{
    u32 i;
    for (i = 0; i < gl_scr.ntic_used; i++) gl_scr.tic[gl_scr.tic_used[i]].seq = seq;
    gl_scr.ntic_used = 0;
    for (i = 0; i < gl_scr.ndfree; i++)
        if (!gl_scr.dfree[i].seq) gl_scr.dfree[i].seq = seq;
    gl_scr.batch++;
    if (gl_scr.ndfree) gl_tex_reap();
}

/* ------------------------------------------------------------ the screen's part */

int gl_tex_open(void)
{
    u32 u;
    gl_scr.batch = 1;
    gl_scr.tic = (struct gl_tic_slot *)gl_alloc(GL_TIC_N * sizeof(struct gl_tic_slot));
    gl_scr.tic_used = (u16 *)gl_alloc(GL_TIC_N * sizeof(u16));
    gl_scr.tsc_tab = (u32 (*)[8])gl_alloc(GL_TSC_N * 32);
    if (!gl_scr.tic || !gl_scr.tic_used || !gl_scr.tsc_tab) {
        gl_tex_close();
        return 1;
    }
    for (u = 0; u < GL_TEX_UNITS; u++) gl_scr.bound_tic[u] = gl_scr.bound_tsc[u] = -1;
    gl_scr.tex_flush = 1;
    return 0;
}

void gl_tex_close(void)
{
    u32 i;
    for (i = 0; i < gl_scr.ndfree; i++) gl_scr.os.bo_free(gl_scr.os.ctx, &gl_scr.dfree[i].bo);
    gl_free(gl_scr.dfree);
    gl_free(gl_scr.tic);
    gl_free(gl_scr.tic_used);
    gl_free(gl_scr.tsc_tab);
    gl_scr.dfree = NULL;
    gl_scr.ndfree = gl_scr.capdfree = 0;
    gl_scr.tic = NULL;
    gl_scr.tic_used = NULL;
    gl_scr.tsc_tab = NULL;
    if (gl_scr.ntex) gl_log("%u texture objects left at close", gl_scr.ntex);
}

/* ------------------------------------------------------------ objects */

static struct gl_texobj *obj_new(GLuint name)
{
    struct gl_texobj *t = (struct gl_texobj *)gl_alloc(sizeof *t);
    if (!t) return NULL;
    t->name = name;
    t->min_filter = GL_NEAREST_MIPMAP_LINEAR;   /* table 6.15 */
    t->mag_filter = GL_LINEAR;
    t->wrap_s = t->wrap_t = t->wrap_r = GL_REPEAT;
    t->priority = 1.0f;
    t->max_aniso = 1.0f;                        /* GL_EXT_texture_filter_anisotropic: isotropic */
    t->max_level = 1000;                        /* GL_SGIS_texture_lod: every level, no clamp */
    t->min_lod = -1000.0f;
    t->max_lod = 1000.0f;
    /* GL 1.4 (table 6.15; docs/history/plans/gl14-plan.md 3.5): TEXTURE_LOD_BIAS 0,
     * GENERATE_MIPMAP false (zeroed), DEPTH_TEXTURE_MODE luminance,
     * TEXTURE_COMPARE_MODE none, TEXTURE_COMPARE_FUNC lequal */
    t->depth_mode = GL_LUMINANCE;
    t->compare_mode = GL_NONE;
    t->compare_func = GL_LEQUAL;
    t->tic = -1;
    t->version = 1;
    gl_scr.ntex++;
    return t;
}

/* the faces an object has: six for a cube map */
static u32 nfaces(const struct gl_texobj *t)
{
    return t->target == GL_TEXTURE_CUBE_MAP_ARB ? 6u : 1u;
}

/* level l of face f (0 for a 2D texture; +X, -X, +Y, -Y, +Z, -Z) */
static struct gl_tex_image *image(struct gl_texobj *t, u32 f, u32 l)
{
    if (!f || !t->faces) return &t->img[l];
    return &t->faces[(f - 1) * GL_TEX_LEVELS + l];
}

int gl_tex_level_ok(const struct gl_tex_target *tt, GLint level)
{
    return level >= 0 && level < GL_TEX_LEVELS && (tt->max >> level) != 0;
}

struct gl_tex_image *gl_tex_image_of(struct gl_texobj *t, u32 f, u32 l)
{
    return image(t, f, l);
}

u32 gl_tex_level_of(const struct gl_texobj *t, u32 f, u32 l, struct g3d_tex_level *lv)
{
    const struct g3d_tex_fmt *fm = gl_tex_fmt(t->chain_hw);
    if (t->target == GL_TEXTURE_3D) return g3d_tex_level3d(fm, t->w0, t->h0, t->d0, l, lv);
    return g3d_tex_level(fm, t->w0, t->h0, l, lv) + f * t->face_stride;
}

static void obj_drop_chain(struct gl_texobj *t)
{
    u32 l, f;
    if (t->tic >= 0) {                  /* the entry describes nothing from now on; its fence still guards it */
        gl_scr.tic[t->tic].obj = NULL;
        t->tic = -1;
    }
    gl_tex_defer_free(&t->bo, t->batch);
    gl_tex_genmip_drop(t, GL_GM_FACES); /* what the chains on the CPU kept describes texels gone */
    t->w0 = t->h0 = t->d0 = t->nlvl = t->face_stride = 0;
    for (f = 0; f < nfaces(t); f++)
        for (l = 0; l < GL_TEX_LEVELS; l++) image(t, f, l)->in_bo = 0;
}

static void obj_unref(struct gl_texobj *t)
{
    if (!t || --t->refs) return;
    obj_drop_chain(t);
    gl_pal_obj_free(t);                 /* its table and its levels' indices (pal.c) */
    gl_free(t->faces);
    gl_free(t);
    gl_scr.ntex--;
}

/* an object's first binding decides its target (3.8.8); a cube map gets
 * its other five faces' images. 0: no memory */
static int obj_target(struct gl_texobj *t, GLenum target)
{
    if (t->target) return 1;
    if (target == GL_TEXTURE_CUBE_MAP_ARB &&
        !(t->faces = (struct gl_tex_image *)gl_alloc(5u * GL_TEX_LEVELS * sizeof(struct gl_tex_image))))
        return 0;
    t->target = target;
    return 1;
}

static u32 hash(GLuint name)
{
    return (name * 2654435761u) >> 22;  /* GL_TEX_HASH = 1024 buckets */
}

static struct gl_texobj *lookup(const struct gl_texns *ns, GLuint name)
{
    struct gl_texobj *t;
    for (t = ns->hash[hash(name)]; t; t = t->next)
        if (t->name == name) return t;
    return NULL;
}

static struct gl_texobj *insert(struct gl_texns *ns, GLuint name)
{
    struct gl_texobj *t = obj_new(name);
    u32 h = hash(name);
    if (!t) return NULL;
    t->refs = 1;                        /* the name's */
    t->next = ns->hash[h];
    ns->hash[h] = t;
    ns->nobj++;
    return t;
}

static void unlink_name(struct gl_texns *ns, struct gl_texobj *t)
{
    struct gl_texobj **pp = &ns->hash[hash(t->name)];
    while (*pp && *pp != t) pp = &(*pp)->next;
    if (*pp) {
        *pp = t->next;
        t->next = NULL;
        ns->nobj--;
        obj_unref(t);
    }
}

static void ns_unref(struct gl_texns *ns)
{
    u32 h;
    if (!ns || --ns->refs) return;
    for (h = 0; h < GL_TEX_HASH; h++)
        while (ns->hash[h]) unlink_name(ns, ns->hash[h]);
    gl_free(ns);
}

/* GL_ARB_texture_env_combine's initial state (its additions to table
 * 6.17) and GL_NV_texture_env_combine4's: the fourth source GL_ZERO with
 * GL_ONE_MINUS_SRC_COLOR / ALPHA, which is one */
static void combine_init(struct gl_combine *cb)
{
    u32 i;
    cb->rgb = cb->alpha = GL_MODULATE;
    for (i = 0; i < 4; i++) {
        cb->src_rgb[i] = cb->src_alpha[i] = i == 0 ? GL_TEXTURE : i == 1 ? GL_PREVIOUS : i == 2 ? GL_CONSTANT : GL_ZERO;
        cb->op_rgb[i] = i < 2 ? GL_SRC_COLOR : i == 2 ? GL_SRC_ALPHA : GL_ONE_MINUS_SRC_COLOR;
        cb->op_alpha[i] = i < 3 ? GL_SRC_ALPHA : GL_ONE_MINUS_SRC_ALPHA;
    }
    cb->rgb_shift = cb->alpha_shift = 0;
}

int gl_tex_context_init(struct gl_context *c, struct gl_texns *ns)
{
    u32 u;
    if (!ns) {
        if (!(ns = (struct gl_texns *)gl_alloc(sizeof *ns))) return 1;
        ns->next_gen = 1;
    }
    if (!(c->def = obj_new(0))) {
        if (!ns->refs) gl_free(ns);
        return 1;
    }
    c->def->target = GL_TEXTURE_2D;
    c->def->refs = 1;                   /* the context's */
    if (!(c->def_cube = obj_new(0)) || !obj_target(c->def_cube, GL_TEXTURE_CUBE_MAP_ARB)) {
        if (c->def_cube) {
            c->def_cube->refs = 1;
            obj_unref(c->def_cube);
        }
        obj_unref(c->def);
        if (!ns->refs) gl_free(ns);
        return 1;
    }
    c->def_cube->refs = 1;
    if (!(c->def_1d = obj_new(0))) {
        obj_unref(c->def_cube);
        obj_unref(c->def);
        if (!ns->refs) gl_free(ns);
        return 1;
    }
    c->def_1d->target = GL_TEXTURE_1D;
    c->def_1d->refs = 1;
    if (!(c->def_3d = obj_new(0))) {
        obj_unref(c->def_1d);
        obj_unref(c->def_cube);
        obj_unref(c->def);
        if (!ns->refs) gl_free(ns);
        return 1;
    }
    c->def_3d->target = GL_TEXTURE_3D;
    c->def_3d->refs = 1;
    ns->refs++;
    c->ns = ns;
    for (u = 0; u < GL_TEX_UNITS; u++) {
        c->bound[u] = c->def;
        c->def->refs++;
        c->bound_cube[u] = c->def_cube;
        c->def_cube->refs++;
        c->bound_1d[u] = c->def_1d;
        c->def_1d->refs++;
        c->bound_3d[u] = c->def_3d;
        c->def_3d->refs++;
        c->env_mode[u] = GL_MODULATE;   /* table 6.16: MODULATE, colour (0, 0, 0, 0) */
        combine_init(&c->comb[u]);
        c->lod_bias[u] = 0.0f;
    }
    return 0;
}

void gl_tex_context_fini(struct gl_context *c)
{
    u32 u;
    for (u = 0; u < GL_TEX_UNITS; u++) {
        obj_unref(c->bound[u]);
        c->bound[u] = NULL;
        obj_unref(c->bound_cube[u]);
        c->bound_cube[u] = NULL;
        obj_unref(c->bound_1d[u]);
        c->bound_1d[u] = NULL;
        obj_unref(c->bound_3d[u]);
        c->bound_3d[u] = NULL;
        c->unit_obj[u] = NULL;
    }
    obj_unref(c->def);
    c->def = NULL;
    obj_unref(c->def_cube);
    c->def_cube = NULL;
    obj_unref(c->def_1d);
    c->def_1d = NULL;
    obj_unref(c->def_3d);
    c->def_3d = NULL;
    ns_unref(c->ns);
    c->ns = NULL;
}

/* DrvShareLists' texture part (context.c gl_drv_share) */
int gl_tex_share(struct gl_context *a, struct gl_context *b)
{
    if (a->ns == b->ns) return 0;
    if (b->ns->nobj) {
        gl_log("share lists: the second context has %u texture names of its own: refused", b->ns->nobj);
        return 1;
    }
    ns_unref(b->ns);
    b->ns = a->ns;
    a->ns->refs++;
    return 0;
}

/* ------------------------------------------------------------ completeness */

static int mipmapped(GLenum f)
{
    return f != GL_NEAREST && f != GL_LINEAR;
}

/* the last level t samples: GL_TEXTURE_MAX_LEVEL or the chain's last */
static u32 last_level(const struct gl_texobj *t)
{
    u32 q = t->nlvl ? t->nlvl - 1 : 0;
    return (u32)t->max_level < q ? (u32)t->max_level : q;
}

/* 3.8.9 with GL_SGIS_texture_lod's levels (GL 1.2 3.8.10) for one face:
 * the base level defined, and for a mipmapping filter every level from it
 * to the last one sampled, of its format, in the sizes the base level
 * implies (which is what lying in the chain says: gli_TexImage2D); a base
 * level above the maximum level is incomplete. The chain's storage must be
 * the base level's (the TIC entry has one format). A cube map's faces
 * also against face 0's base level (ARB_texture_cube_map: square, the
 * same size and storage) */
static int face_complete(struct gl_texobj *t, u32 f)
{
    const struct gl_tex_image *b, *b0;
    u32 l, q;
    if ((u32)t->base_level >= GL_TEX_LEVELS) return 0;
    b = image(t, f, (u32)t->base_level);
    b0 = &t->img[t->base_level];
    if (!b->w || !b->in_bo || b->hw != t->chain_hw) return 0;
    if (f && (b->w != b0->w || b->h != b0->h || b->base != b0->base || b->hw != b0->hw)) return 0;
    if (t->target == GL_TEXTURE_CUBE_MAP_ARB && b->w != b->h) return 0;
    if (!mipmapped(t->min_filter)) return 1;
    q = last_level(t);
    if ((u32)t->base_level > q || t->base_level > t->max_level) return 0;
    for (l = (u32)t->base_level + 1; l <= q; l++) {
        const struct gl_tex_image *m = image(t, f, l);
        if (!m->w || m->base != b->base || m->hw != b->hw || !m->in_bo) return 0;
        /* GL_EXT_paletted_texture: levels of indices of other precisions do
         * not match ("the texture will be inconsistent") */
        if (b->base == GL_BASE_INDEX && m->internal != b->internal) return 0;
    }
    return 1;
}

int gl_tex_complete(struct gl_texobj *t)
{
    u32 f;
    if (t->complete_ver_ok && t->complete_ver == t->version) return t->complete;
    t->complete = 1;
    for (f = 0; f < nfaces(t) && t->complete; f++) t->complete = (u8)face_complete(t, f);
    t->complete_ver = t->version;
    t->complete_ver_ok = 1;
    return t->complete;
}

/* ------------------------------------------------------------ the chain, uploads */

static void m1(struct pb *p, u32 mthd, u32 v)
{
    pb_method1(p, S3D, mthd, v);
}

/* storages a and b lay a chain out alike: the bytes of a texel or block
 * and the block (an RGBA8 and an RGBX8 chain, a DXT1 and an RGB DXT1, a
 * DXT3 and a DXT5 one) */
static int same_layout(u32 a, u32 b)
{
    const struct g3d_tex_fmt *x = gl_tex_fmt(a), *y = gl_tex_fmt(b);
    return x->bpb == y->bpb && x->bw == y->bw;
}

/* the bytes a 3D chain of level 0 w x h x d in storage th takes */
static u32 size3d(u32 th, u32 w, u32 h, u32 d)
{
    return g3d_tex_size3d(gl_tex_fmt(th), w, h, d, g3d_tex_levels3d(w, h, d));
}

/* a new chain for level 0 of w x h (x d for a 3D texture) in storage th:
 * every level (of the six faces of a cube map), the old chain (and the
 * levels in it) freed once the GPU is done with it */
static int chain_alloc(struct gl_context *c, struct gl_texobj *t, u32 w, u32 h, u32 d, u32 th)
{
    const struct g3d_tex_fmt *f = gl_tex_fmt(th);
    int is3d = t->target == GL_TEXTURE_3D;
    u32 n = is3d ? g3d_tex_levels3d(w, h, d) : g3d_tex_levels(w, h), l, fc, keep = 0, nf = nfaces(t);
    u64 size = ((u64)(is3d ? g3d_tex_size3d(f, w, h, d, n) : g3d_tex_size(f, w, h, n, nf)) + 4095u) & ~(u64)4095u;
    struct gl_bo bo;
    for (fc = 0; fc < nf; fc++)
        for (l = fc ? 0 : 1; l < GL_TEX_LEVELS; l++) keep += image(t, fc, l)->in_bo;
    /* once a context: a program that makes and deletes many textures (the
     * Serious Engine's shadow maps) would log it for each, and a line costs
     * about 2 ms in a VM, written a byte at a time to the debug port */
    if (t->bo.handle && keep && !(c->logged & GL_LOG_LEVEL0)) {
        /* (with GL 1.4's GL_GENERATE_MIPMAP on, the image of the base
         * level that follows generates them, genmip.c) */
        const char *again = gl_tex_genmip_on(t, 0) ? "are generated again (GL_GENERATE_MIPMAP)" : "must be given again";
        c->logged |= GL_LOG_LEVEL0;
        if (is3d)
            gl_log("texture %u: level 0 now %ux%ux%u: the other levels %s (each context logs this once)", t->name, w,
                   h, d, again);
        else
            gl_log("texture %u: level 0 now %ux%u: the other levels %s (each context logs this once)", t->name, w, h,
                   again);
    }
    obj_drop_chain(t);
    memset(&bo, 0, sizeof bo);
    if (is3d && size > GL_3D_BYTES) {   /* beyond what a proxy says fits (gl_tex_image) */
        gl_log("texture %u: %ux%ux%u, %u levels (%u KiB): more than a 3D texture may take", t->name, w, h, d, n,
               (u32)(size >> 10));
        gl_error(c, GL_OUT_OF_MEMORY);
        return 1;
    }
    if (gl_scr.os.bo_alloc(gl_scr.os.ctx, size, G3D_TEX_KIND, 0, &bo)) {
        /* what waits to be freed may be in the way: once more after the GPU is idle */
        gl_idle();
        gl_tex_reap();
        if (gl_scr.os.bo_alloc(gl_scr.os.ctx, size, G3D_TEX_KIND, 0, &bo)) {
            if (is3d)
                gl_log("texture %u: %ux%ux%u, %u levels (%u KiB): no memory", t->name, w, h, d, n, (u32)(size >> 10));
            else
                gl_log("texture %u: %ux%u, %u levels (%u KiB): no memory", t->name, w, h, n, (u32)(size >> 10));
            gl_error(c, GL_OUT_OF_MEMORY);
            return 1;
        }
    }
    t->bo = bo;
    t->w0 = w;
    t->h0 = h;
    t->d0 = is3d ? d : 0;
    t->nlvl = n;
    t->face_stride = nf > 1 ? g3d_tex_face_stride(f, w, h, n) : 0;
    t->chain_hw = (u8)th;
    t->pver++;                          /* the TSC entry's border colour follows the storage (border_hw) */
    return 0;
}

int gl_tex_put_rows(struct gl_texobj *t, u32 fc, u32 l, u32 z, u32 x, u32 y, u32 w, u32 h, gl_tex_row_fn row,
                    void *ctx)
{
    const struct g3d_tex_fmt *f = gl_tex_fmt(image(t, fc, l)->hw);
    struct pb *p = gl_scr.pb;
    struct g3d_tex_level lv;
    u32 off = gl_tex_level_of(t, fc, l, &lv), spitch = (w * f->bpb + 63u) & ~63u;
    u32 band, y0, n, r, ppb = f->bpb / f->cpb;   /* the raw copy's pixels a texel or block (a DXT block: 2 or 4) */
    if (!w || !h) return 0;
    gl_tex_genmip_wrote(t, fc, l);      /* what a CPU chain kept goes unless the generation follows (genmip.c) */
    /* slice z of a 3D level: the 2D engine's destination at the slice's
     * offset with the level's tile mode and depth (pushbuf/g3d_tex.h); a
     * 2D level is its slice 0 of depth 1 */
    off += g3d_tex_zslice(&lv, z);
    band = BAND / spitch;
    if (!band) band = 1;
    pb_space(p, 2);
    m1(p, NV50_3D_GRAPH_SERIALIZE, 0);  /* a queued draw reads the old texels first */
    for (y0 = 0; y0 < h; y0 += n) {
        gpu_addr src;
        u8 *dst;
        n = h - y0 < band ? h - y0 : band;
        if (!(dst = (u8 *)gl_ring_bytes(spitch * n, &src))) return 1;
        for (r = 0; r < n; r++) row(ctx, y0 + r, dst + r * spitch);
        (void)*(volatile u8 *)(dst + (n - 1) * spitch);   /* the rows land before the kick's write */
        pb_space(p, 2 * PB_NV50_2D_SURFACE_WORDS + PB_NV50_2D_BLIT_WORDS);
        pb_nv50_2d_surface_tiled3d(p, 0, t->bo.gpu + off, lv.tile_mode, lv.depth, 0, lv.bx * ppb, lv.by, f->copy);
        pb_nv50_2d_surface(p, 1, src, spitch, w * ppb, n, f->copy);
        pb_nv50_2d_blit(p, x * ppb, y + y0, w * ppb, n, 0, 0);
    }
    t->batch = gl_scr.batch;
    gl_scr.tex_flush = 1;
    return 0;
}

int gl_tex_get_rect(struct gl_texobj *t, u32 fc, u32 l, u32 z, u32 x, u32 y, u32 w, u32 h, gl_tex_get_fn row,
                    void *ctx)
{
    const struct g3d_tex_fmt *f = gl_tex_fmt(image(t, fc, l)->hw);
    struct pb *p = gl_scr.pb;
    struct g3d_tex_level lv;
    u32 off = gl_tex_level_of(t, fc, l, &lv), ppb = f->bpb / f->cpb, spitch, band, y0, n, r;
    const u8 *base;
    spitch = (w * f->bpb + 63u) & ~63u;
    band = GL_STAGING_SIZE / spitch;
    /* a slice of a 3D level is the source at its offset, layer 0 (a source
     * layer other than 0 is a DATA_ERROR on the card, pushbuf/g3d_tex.h) */
    off += g3d_tex_zslice(&lv, z);
    for (y0 = 0; y0 < h; y0 += n) {
        n = h - y0 < band ? h - y0 : band;
        pb_space(p, 2 + 2 * PB_NV50_2D_SURFACE_WORDS + PB_NV50_2D_BLIT_WORDS);
        m1(p, NV50_3D_GRAPH_SERIALIZE, 0);      /* the uploads and copies queued before have landed */
        pb_nv50_2d_surface(p, 0, gl_scr.staging.gpu, spitch, w * ppb, n, f->copy);
        pb_nv50_2d_surface_tiled3d(p, 1, t->bo.gpu + off, lv.tile_mode, lv.depth, 0, lv.bx * ppb, lv.by, f->copy);
        pb_nv50_2d_blit(p, 0, 0, w * ppb, n, x * ppb, y + y0);
        if (!(base = gl_staging_fetch(n * spitch))) return 1;
        for (r = 0; r < n; r++) row(ctx, y0 + r, base + (u64)r * spitch);
    }
    return 0;
}

int gl_tex_get_rows(struct gl_texobj *t, u32 fc, u32 l, u32 z, gl_tex_get_fn row, void *ctx)
{
    struct g3d_tex_level lv;
    gl_tex_level_of(t, fc, l, &lv);
    return gl_tex_get_rect(t, fc, l, z, 0, 0, lv.bx, lv.by, row, ctx);
}

/* rows of a client image converted into the storage: the image is iw x
 * ih groups under the unpack state ps (its skips moved to the rows and
 * columns taken), unpacked by the pixel core with the transfer operations
 * (3.6.3: glTexImage's pixels go through them), or by convert_row when
 * they are unsigned bytes of a colour format and the transfer changes
 * nothing; GL 1.4's depths (`depth`: GL_DEPTH_COMPONENT data into a depth
 * level) by the pixel core's depth unpack straight into the level's
 * floats (table 2.6, GL_DEPTH_SCALE and _BIAS, clamped to [0, 1]: 3.8.1
 * as for glDrawPixels, 3.6.5) */
struct client_rows {
    const struct gl_context *c;
    struct gl_pixelstore ps;
    u32 th, w, iw, ih, fast, depth;
    u32 three, img;                 /* a 3D image (read by gl_px_row3), and the image the slice's rows are from */
    GLenum format, type;
    const u8 *pixels;
    GLubyte *rgba;                  /* w groups, when not fast */
};

static void client_row(void *ctx, u32 r, u8 *dst)
{
    const struct client_rows *k = (const struct client_rows *)ctx;
    u32 bit;
    const u8 *src = k->three ? gl_px_row3(&k->ps, k->iw, k->ih, k->format, k->type, k->pixels, k->img, r, &bit)
                             : gl_px_row(&k->ps, k->iw, k->ih, k->format, k->type, k->pixels, r, &bit);
    if (k->depth) {
        gl_px_unpack_depth(k->c, &k->ps, k->type, src, k->w, (GLfloat *)(void *)dst, GL_PX_XFER);
        return;
    }
    if (k->fast) {
        convert_row(k->th, k->format, k->type, src, dst, k->w);
        return;
    }
    gl_px_unpack_rgba8(k->c, &k->ps, k->format, k->type, src, bit, k->w, k->rgba, GL_PX_XFER);
    convert_row(k->th, GL_RGBA, GL_UNSIGNED_BYTE, k->rgba, dst, k->w);
}

/* the rows of a client image of iw x ih groups (x d images when `three`:
 * 1.2.1 3.8.1) at pixels, from its group (sx, sy) of image sz on (a border
 * or a sub-image's part on the border skipped), w texels a row of storage
 * th (RGBA bytes for a storage of blocks: the encoder's); 0, or 1 with
 * GL_OUT_OF_MEMORY (k->rgba freed by the caller) */
static int client_init(struct gl_context *c, struct client_rows *k, u32 th, u32 w, GLenum format, GLenum type,
                       const GLvoid *pixels, u32 iw, u32 ih, u32 sx, u32 sy, u32 sz, u32 three)
{
    k->c = c;
    k->ps = c->unpack;
    k->ps.skip_pixels += (GLint)sx;
    k->ps.skip_rows += (GLint)sy;
    if (!k->ps.row_length) k->ps.row_length = (GLint)iw;   /* the skipped groups keep the rows' length */
    k->three = three;
    k->img = 0;
    if (three) {                        /* the skipped rows keep the images' height */
        k->ps.skip_images += (GLint)sz;
        if (k->ps.image_height <= 0) k->ps.image_height = (GLint)ih;
    }
    k->th = gl_th_block(th) != 1 ? GL_TH_RGBA8 : th;
    k->w = w;
    k->iw = iw;
    k->ih = ih;
    k->format = format;
    k->type = type;
    k->pixels = (const u8 *)pixels;
    k->depth = th == GL_TH_Z32F;
    k->fast = !k->depth && type == GL_UNSIGNED_BYTE && format != GL_COLOR_INDEX && gl_px_color_identity(c);
    k->rgba = NULL;
    if (!k->fast && !k->depth && !(k->rgba = (GLubyte *)gl_alloc(w * 4u))) {
        gl_error(c, GL_OUT_OF_MEMORY);
        return 1;
    }
    return 0;
}

/* GL 1.4's mipmap generation from the client's image (genmip.c): slice z
 * of the base level, its rows `pitch` bytes apart */
static void client_fill(void *ctx, u32 z, u32 h, u8 *dst, u32 pitch)
{
    struct client_rows *k = (struct client_rows *)ctx;
    u32 r;
    k->img = z;
    for (r = 0; r < h; r++) client_row(k, r, dst + (u64)r * pitch);
}

/* rows y .. y + h - 1, columns x .. x + w - 1 of level l of face fc's
 * chain (slices z .. z + d - 1 of a 3D level) from the client image of iw
 * x ih groups (x d images when `three`: 1.2.1 3.8.1) at pixels, from its
 * group (sx, sy) of image sz on (a border or a sub-image's part on the
 * border skipped) */
static int upload(struct gl_context *c, struct gl_texobj *t, u32 fc, u32 l, u32 x, u32 y, u32 z, u32 w, u32 h,
                  u32 d, GLenum format, GLenum type, const GLvoid *pixels, u32 iw, u32 ih, u32 sx, u32 sy, u32 sz,
                  u32 three)
{
    struct client_rows k;
    int r = 0;
    u32 i, tc = gl_th_block(image(t, fc, l)->hw) != 1;  /* an S3TC level: RGBA rows for the encoder (texcomp.c) */
    if (client_init(c, &k, image(t, fc, l)->hw, w, format, type, pixels, iw, ih, sx, sy, sz, three)) return 1;
    for (i = 0; i < d && !r; i++) {
        k.img = i;
        r = tc ? gl_tc_put_rgba(c, t, fc, l, x, y, w, h, client_row, &k)
               : gl_tex_put_rows(t, fc, l, z + i, x, y, w, h, client_row, &k);
    }
    gl_free(k.rgba);
    return r;
}

/* ------------------------------------------------------------ entries: objects */

void gli_GenTextures(struct gl_context *c, GLsizei n, GLuint *names)
{
    GLsizei i;
    GL_OUTSIDE(c);
    if (n < 0) {
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    for (i = 0; i < n && names; i++) {
        GLuint k = c->ns->next_gen;
        while (k == 0 || lookup(c->ns, k)) k++;     /* names the application chose itself are taken too */
        if (!insert(c->ns, k)) {
            gl_error(c, GL_OUT_OF_MEMORY);
            return;
        }
        names[i] = k;
        c->ns->next_gen = k + 1;
    }
}

static int cube_ext(void)
{
    return gl_has_cube();
}

void gli_BindTexture(struct gl_context *c, GLenum target, GLuint name)
{
    struct gl_texobj *t, **slot, *def;
    GL_OUTSIDE(c);
    if (target == GL_TEXTURE_2D) {
        slot = &c->bound[c->active_unit];
        def = c->def;
    } else if (target == GL_TEXTURE_1D) {
        slot = &c->bound_1d[c->active_unit];
        def = c->def_1d;
    } else if (target == GL_TEXTURE_CUBE_MAP_ARB && cube_ext()) {
        slot = &c->bound_cube[c->active_unit];
        def = c->def_cube;
    } else if (target == GL_TEXTURE_3D && gl_has_tex3d()) {
        slot = &c->bound_3d[c->active_unit];
        def = c->def_3d;
    } else {
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
    if (!name) {
        t = def;
    } else if (!(t = lookup(c->ns, name))) {
        if (!(t = insert(c->ns, name))) {
            gl_error(c, GL_OUT_OF_MEMORY);
            return;
        }
    }
    if (!obj_target(t, target)) {
        gl_error(c, GL_OUT_OF_MEMORY);
        return;
    }
    if (t->target != target) {          /* bound to the other target before (3.8.8) */
        gl_error(c, GL_INVALID_OPERATION);
        return;
    }
    if (*slot == t) return;
    t->refs++;
    obj_unref(*slot);
    *slot = t;
    c->dirty |= GL_D_TEX;
}

void gli_DeleteTextures(struct gl_context *c, GLsizei n, const GLuint *names)
{
    GLsizei i;
    u32 u;
    GL_OUTSIDE(c);
    if (n < 0) {
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    for (i = 0; i < n && names; i++) {
        struct gl_texobj *t;
        if (!names[i] || !(t = lookup(c->ns, names[i]))) continue;   /* 0 and unused names are ignored */
        for (u = 0; u < GL_TEX_UNITS; u++) {
            if (c->bound[u] == t) {     /* 3.8.8: a bound texture deleted binds the default */
                c->bound[u] = c->def;
                c->def->refs++;
                obj_unref(t);
                c->dirty |= GL_D_TEX;
            }
            if (c->bound_cube[u] == t) {
                c->bound_cube[u] = c->def_cube;
                c->def_cube->refs++;
                obj_unref(t);
                c->dirty |= GL_D_TEX;
            }
            if (c->bound_1d[u] == t) {
                c->bound_1d[u] = c->def_1d;
                c->def_1d->refs++;
                obj_unref(t);
                c->dirty |= GL_D_TEX;
            }
            if (c->bound_3d[u] == t) {
                c->bound_3d[u] = c->def_3d;
                c->def_3d->refs++;
                obj_unref(t);
                c->dirty |= GL_D_TEX;
            }
        }
        unlink_name(c->ns, t);
    }
}

GLboolean gli_IsTexture(struct gl_context *c, GLuint name)
{
    struct gl_texobj *t;
    if (c->in_begin) {
        gl_error(c, GL_INVALID_OPERATION);
        return GL_FALSE;
    }
    return name && (t = lookup(c->ns, name)) != NULL && t->target ? GL_TRUE : GL_FALSE;
}

/* ------------------------------------------------------------ entries: images */

/* GL 1.1 3.8.1: a size is 2^n (+ 2 * border); the largest GL_TEX_MAX
 * (GL_3D_MAX for a 3D texture: the level's own limit is checked apart) */
static int size_ok(GLsizei v)
{
    return v >= 0 && v <= GL_TEX_MAX && (v & (v - 1)) == 0;
}

static u32 max3(u32 a, u32 b, u32 c)
{
    u32 m = a > b ? a : b;
    return m > c ? m : c;
}

int gl_tex_target_of(struct gl_context *c, GLenum target, u32 dims, int proxies, struct gl_tex_target *tt)
{
    memset(tt, 0, sizeof *tt);
    tt->max = GL_TEX_MAX;
    tt->dims = 2;
    if ((dims & GL_TT_2D) && target == GL_TEXTURE_2D) {
        tt->obj = c->bound[c->active_unit];
        return 1;
    }
    if ((dims & GL_TT_1D) && target == GL_TEXTURE_1D) {
        tt->obj = c->bound_1d[c->active_unit];
        tt->dims = 1;
        return 1;
    }
    if ((dims & GL_TT_2D) && target >= GL_TEXTURE_CUBE_MAP_POSITIVE_X_ARB &&
        target <= GL_TEXTURE_CUBE_MAP_NEGATIVE_Z_ARB && cube_ext()) {
        tt->obj = c->bound_cube[c->active_unit];
        tt->face = target - GL_TEXTURE_CUBE_MAP_POSITIVE_X_ARB;
        tt->max = GL_CUBE_MAX;
        tt->cube = 1;
        return 1;
    }
    if ((dims & GL_TT_3D) && target == GL_TEXTURE_3D && gl_has_tex3d()) {
        tt->obj = c->bound_3d[c->active_unit];
        tt->max = GL_3D_MAX;
        tt->dims = 3;
        return 1;
    }
    if (proxies && (dims & GL_TT_2D) && target == GL_PROXY_TEXTURE_2D) {
        tt->proxy = c->proxy[1];
        return 1;
    }
    if (proxies && (dims & GL_TT_1D) && target == GL_PROXY_TEXTURE_1D) {
        tt->proxy = c->proxy[0];
        tt->dims = 1;
        return 1;
    }
    if (proxies && (dims & GL_TT_3D) && target == GL_PROXY_TEXTURE_3D && gl_has_tex3d()) {
        tt->proxy = c->proxy[2];
        tt->max = GL_3D_MAX;
        tt->dims = 3;
        return 1;
    }
    /* the cube map proxy (GL_ARB_texture_cube_map, GL 1.3 3.8.1): one set
     * of levels for all faces, square, up to GL_CUBE_MAX */
    if (proxies && (dims & GL_TT_2D) && target == GL_PROXY_TEXTURE_CUBE_MAP_ARB && cube_ext()) {
        tt->proxy = c->proxy[3];
        tt->max = GL_CUBE_MAX;
        tt->cube = 1;
        return 1;
    }
    gl_error(c, GL_INVALID_ENUM);
    return 0;
}

/* the object a parameter call's target names: the active unit's 2D or 1D
 * texture, (GL_ARB_texture_cube_map) its cube map or (GL 1.2) its 3D
 * texture */
static struct gl_texobj *param_target(struct gl_context *c, GLenum target)
{
    if (target == GL_TEXTURE_2D) return c->bound[c->active_unit];
    if (target == GL_TEXTURE_1D) return c->bound_1d[c->active_unit];
    if (target == GL_TEXTURE_CUBE_MAP_ARB && cube_ext()) return c->bound_cube[c->active_unit];
    if (target == GL_TEXTURE_3D && gl_has_tex3d()) return c->bound_3d[c->active_unit];
    gl_error(c, GL_INVALID_ENUM);
    return NULL;
}

/* E4: a border's texels are not stored, logged once a context */
static void border_note(struct gl_context *c)
{
    if (!(c->logged & GL_LOG_TEXBORDER)) {
        c->logged |= GL_LOG_TEXBORDER;
        gl_log("texture image with a border: border texels dropped (E4; sampling beyond the edge takes the wrap "
               "mode and GL_TEXTURE_BORDER_COLOR)");
    }
}

struct gl_tex_image *gl_tex_image(struct gl_context *c, u32 dims, GLenum target, GLint level, GLint internal,
                                  GLsizei w, GLsizei h, GLsizei d, GLint border, GLenum format, GLenum type,
                                  const GLvoid *pixels)
{
    struct gl_tex_target tt;
    struct gl_texobj *t;
    struct gl_tex_image *im;
    u32 base, th, ok, face, max, three = dims == 3;
    GLsizei iw, ih, id;
    GLenum e;
    if (!gl_tex_target_of(c, target, 1u << (dims - 1), 1, &tt)) return NULL;
    /* GL_EXT_paletted_texture: GL_COLOR_INDEX is a proxy's question for the
     * index format the driver suggests (G4): GL_COLOR_INDEX8_EXT */
    if (internal == GL_COLOR_INDEX && !tt.obj && gl_has_paltex()) internal = GL_COLOR_INDEX8_EXT;
    if (!gl_tex_level_ok(&tt, level) || !(base = gl_tex_base_of(internal)) || border < 0 || border > 1 ||
        w < 0 || h < 0 || d < 0) {
        gl_error(c, GL_INVALID_VALUE);
        return NULL;
    }
    /* a generic compressed format: its base format; an S3TC one in 1D, 3D or
     * with a border likewise (3.8.1; texcomp.c) */
    internal = gl_tc_internal(internal, dims, border);
    t = tt.obj;
    max = tt.max;
    face = tt.face;
    iw = w - 2 * border;
    ih = dims == 1 ? h : h - 2 * border;    /* a 1D image has no border in t (its height is 1) */
    id = three ? d - 2 * border : 1;        /* nor a 1D or 2D one in r */
    if (tt.cube && t && w != h) {       /* square faces (1.3 3.8.1; the proxy: zeroed below) */
        gl_error(c, GL_INVALID_VALUE);
        return NULL;
    }
    /* 2^n + 2 border (3.8.1) */
    if (iw < 0 || ih < 0 || id < 0 || (iw & (iw - 1)) || (ih & (ih - 1)) || (id & (id - 1))) {
        gl_error(c, GL_INVALID_VALUE);
        return NULL;
    }
    if (base == GL_BASE_INDEX) {        /* GL_COLOR_INDEX of an integer type alone (pal.c, G4) */
        if (!gl_pal_data_ok(c, format, type)) return NULL;
    } else if ((e = check_format(c, format, type)) != GL_NO_ERROR) {
        gl_error(c, e);
        return NULL;
    }
    /* GL 1.4 3.8.1: depth data for a depth texture alone, and a depth
     * texture on the 1D and 2D targets and their proxies alone */
    if (!pairing_ok(c, base, format)) return NULL;
    if (base == GL_BASE_DEPTH && (tt.cube || tt.dims == 3)) {
        gl_error_why(c, GL_INVALID_OPERATION, "a depth texture on a %s target", tt.cube ? "cube map" : "3D");
        return NULL;
    }
    if ((th = gl_tc_storage(internal)) == GL_TH_COUNT) th = th_of(base);    /* an S3TC format: its blocks */
    /* a size beyond the level's largest is an error, but a proxy the level
     * could not hold is zeroed (3.8.1); a 3D proxy also when the chain its
     * level implies would take more than GL_3D_BYTES, the cube map proxy
     * when its level is not square (1.3 3.8.1: "the maximum allowable width
     * and height of a cube map texture must be the same"; the error is the
     * faces' only) */
    if (!t) {
        im = &tt.proxy[level];
        memset(im, 0, sizeof *im);
        if (!size_ok(iw) || !size_ok(ih) || !size_ok(id) || (tt.cube && w != h) ||
            (GLint)(max >> level) < (GLint)max3((u32)iw, (u32)ih, three ? (u32)id : 0u))
            return NULL;
        if (three && iw && ih && id && size3d(th, (u32)iw << level, (u32)ih << level, (u32)id << level) > GL_3D_BYTES)
            return NULL;
        im->w = (u32)iw;
        im->h = (u32)ih;
        im->d = three ? (u32)id : 0;
        im->internal = internal;
        im->base = (u8)base;
        im->hw = (u8)th;
        im->border = (u8)border;
        return NULL;
    }
    if (!size_ok(iw) || !size_ok(ih) || !size_ok(id) || (GLint)(max >> level) < (GLint)max3((u32)iw, (u32)ih, three ? (u32)id : 0u)) {
        gl_error(c, GL_INVALID_VALUE);
        return NULL;
    }
    if (border) border_note(c);
    if (gl_scr.lost) return NULL;
    im = image(t, face, (u32)level);
    t->version++;
    gl_pal_image_free(im);              /* an index level's indices go with its image (pal.c) */
    if (!iw || !ih || !id) {            /* a zero-sized image: the level is undefined (3.8.9) */
        memset(im, 0, sizeof *im);
        return NULL;
    }
    /* a place in the chain: level 0 decides the chain; a level before
     * level 0 makes one for the size it implies */
    if (level == 0) {
        if (!t->bo.handle || t->w0 != (u32)iw || t->h0 != (u32)ih || (three && t->d0 != (u32)id) ||
            !same_layout(t->chain_hw, th)) {
            if (chain_alloc(c, t, (u32)iw, (u32)ih, (u32)id, th)) {
                memset(im, 0, sizeof *im);
                return NULL;
            }
        } else if (t->chain_hw != th) {
            t->chain_hw = (u8)th;       /* the same layout, another format: a new TIC entry, */
            t->pver++;                  /* and a TSC entry for its border colour (border_hw) */
            if (t->tic >= 0) {
                gl_scr.tic[t->tic].obj = NULL;
                t->tic = -1;
            }
        }
        ok = 1;
    } else {
        u32 w0 = (u32)iw << level, h0 = dims == 1 ? 1u : (u32)ih << level, d0 = three ? (u32)id << level : 1u;
        if (!t->bo.handle && w0 <= max && h0 <= max && d0 <= max && chain_alloc(c, t, w0, h0, d0, th)) {
            memset(im, 0, sizeof *im);
            return NULL;
        }
        ok = t->bo.handle && (u32)level < t->nlvl && same_layout(t->chain_hw, th) &&
             (t->w0 >> level ? t->w0 >> level : 1) == (u32)iw && (t->h0 >> level ? t->h0 >> level : 1) == (u32)ih &&
             (!three || (t->d0 >> level ? t->d0 >> level : 1) == (u32)id);
        if (!ok && !(t->logged & 2)) {
            t->logged |= 2;
            if (three)
                gl_log("texture %u: level %d (%dx%dx%d) does not fit the chain of level 0 (%ux%ux%u): the texture is "
                       "incomplete", t->name, level, iw, ih, id, t->w0, t->h0, t->d0);
            else
                gl_log("texture %u: level %d (%dx%d) does not fit the chain of level 0 (%ux%u): the texture is "
                       "incomplete", t->name, level, iw, ih, t->w0, t->h0);
        }
    }
    im->w = (u32)iw;
    im->h = (u32)ih;
    im->d = three ? (u32)id : 0;
    im->internal = internal;
    im->base = (u8)base;
    im->hw = (u8)th;
    im->in_bo = (u8)ok;
    im->border = (u8)border;
    if (base == GL_BASE_INDEX) {
        /* the indices kept, the chain's texels converted from them (pal.c);
         * no generated levels below (G12: genmip.c gl_tex_genmip_on) */
        if (gl_pal_level(c, t, im, (u32)level)) {
            memset(im, 0, sizeof *im);
            return NULL;
        }
        if (level == t->base_level) gl_tex_genmip_drop(t, face);
        gl_pal_store(c, t, face, (u32)level, 0, 0, 0, (u32)iw, (u32)ih, (u32)id, type, pixels, (u32)w, (u32)h,
                     (u32)border, dims == 1 ? 0u : (u32)border, three ? (u32)border : 0u, three);
        return ok ? im : NULL;
    }
    /* an image of the base level redefines what the face's record
     * describes (a NULL image with another storage writes nothing the hook
     * would see); a generation below makes a new one. A lower level's
     * image without pixels leaves the kept levels right */
    if (level == t->base_level) gl_tex_genmip_drop(t, face);
    if (ok && pixels &&
        upload(c, t, face, (u32)level, 0, 0, 0, (u32)iw, (u32)ih, (u32)id, format, type, pixels, (u32)w, (u32)h,
               (u32)border, dims == 1 ? 0u : (u32)border, three ? (u32)border : 0u, three))
        pixels = NULL;                  /* nothing uploaded: the levels below are only defined */
    if (ok && gl_tex_genmip_on(t, (u32)level)) {
        /* GL 1.4's automatic mipmap generation (3.8.8, genmip.c): without
         * pixels the levels are defined, their texels undefined; on the
         * CPU's path from the client's image again (no read-back) */
        if (!pixels || !gl_tex_genmip_cpu(t, th)) {
            gl_tex_genmip(c, t, face, (u32)level, NULL, pixels != NULL);
        } else {
            struct client_rows k;
            struct gl_genmip_src src;
            if (!client_init(c, &k, th, (u32)iw, format, type, pixels, (u32)w, (u32)h, (u32)border,
                             dims == 1 ? 0u : (u32)border, three ? (u32)border : 0u, three)) {
                src.fill = client_fill;
                src.ctx = &k;
                src.stored = gl_th_block(th) == 1;
                gl_tex_genmip(c, t, face, (u32)level, &src, 1);
            } else {
                gl_tex_genmip_drop(t, face);    /* the base level changed, no generation follows (genmip.c) */
            }
            gl_free(k.rgba);
        }
    }
    return ok ? im : NULL;
}

void gli_TexImage2D(struct gl_context *c, GLenum target, GLint level, GLint internal, GLsizei w, GLsizei h,
                    GLint border, GLenum format, GLenum type, const GLvoid *pixels)
{
    GL_OUTSIDE(c);
    gl_tex_image(c, 2, target, level, internal, w, h, 1, border, format, type, pixels);
}

void gl_tex_subimage(struct gl_context *c, u32 dims, GLenum target, GLint level, GLint x, GLint y, GLint z,
                     GLsizei w, GLsizei h, GLsizei d, GLenum format, GLenum type, const GLvoid *pixels)
{
    struct gl_tex_target tt;
    struct gl_texobj *t;
    struct gl_tex_image *im;
    s64 x0, y0, z0, x1, y1, z1, b, bh, bd, id;
    u32 three = dims == 3;
    GLenum e;
    if (!gl_tex_target_of(c, target, 1u << (dims - 1), 0, &tt)) return;
    t = tt.obj;
    if (!gl_tex_level_ok(&tt, level)) {
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    im = image(t, tt.face, (u32)level);
    if (im->w && im->base == GL_BASE_INDEX) {
        /* an index level takes GL_COLOR_INDEX alone (pal.c, G4) */
        if (!gl_pal_data_ok(c, format, type)) return;
    } else if ((e = check_format(c, format, type)) != GL_NO_ERROR) {
        gl_error(c, e);
        return;
    }
    if (!im->w) {                       /* 3.8.2: the image must exist */
        gl_error(c, GL_INVALID_OPERATION);
        return;
    }
    /* offsets count from the interior: the border lies at -1 and at the
     * interior's size (3.8.2); a 1D image has neither in t, a 1D or 2D one
     * none in r */
    b = im->border;
    bh = dims == 1 ? 0 : b;
    bd = three ? b : 0;
    id = three ? (s64)im->d : 1;
    if (w < 0 || h < 0 || d < 0 || x < -b || y < -bh || z < -bd || (s64)x + w > (s64)im->w + b ||
        (s64)y + h > (s64)im->h + bh || (s64)z + d > id + bd) {
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    if (!pairing_ok(c, im->base, format)) return;   /* GL 1.4 3.8.2: depth data into a depth level alone */
    if (!gl_tc_sub_ok(c, im, x, y, w, h)) return;     /* an S3TC level: the extension's block rule */
    if (!w || !h || !d || !pixels || gl_scr.lost) return;
    if (im->base == GL_BASE_INDEX) {    /* the indices, converted while the chain is current (pal.c) */
        x0 = x < 0 ? 0 : x;
        y0 = y < 0 ? 0 : y;
        z0 = z < 0 ? 0 : z;
        x1 = (s64)x + w > (s64)im->w ? (s64)im->w : (s64)x + w;
        y1 = (s64)y + h > (s64)im->h ? (s64)im->h : (s64)y + h;
        z1 = (s64)z + d > id ? id : (s64)z + d;
        if (x1 <= x0 || y1 <= y0 || z1 <= z0) return;
        t->version++;
        gl_pal_store(c, t, tt.face, (u32)level, (u32)x0, (u32)y0, (u32)z0, (u32)(x1 - x0), (u32)(y1 - y0),
                     (u32)(z1 - z0), type, pixels, (u32)w, (u32)h, (u32)(x0 - x), (u32)(y0 - y), (u32)(z0 - z), three);
        return;
    }
    if (!im->in_bo) {
        if (!(t->logged & 4)) {
            t->logged |= 4;
            gl_log("texture %u: glTexSubImage of level %d, which has no place in the chain: not stored", t->name, level);
        }
        return;
    }
    /* E4 (X2): the part on the border is dropped */
    x0 = x < 0 ? 0 : x;
    y0 = y < 0 ? 0 : y;
    z0 = z < 0 ? 0 : z;
    x1 = (s64)x + w > (s64)im->w ? (s64)im->w : (s64)x + w;
    y1 = (s64)y + h > (s64)im->h ? (s64)im->h : (s64)y + h;
    z1 = (s64)z + d > id ? id : (s64)z + d;
    if (x1 <= x0 || y1 <= y0 || z1 <= z0) return;
    t->version++;
    if (!upload(c, t, tt.face, (u32)level, (u32)x0, (u32)y0, (u32)z0, (u32)(x1 - x0), (u32)(y1 - y0),
                (u32)(z1 - z0), format, type, pixels, (u32)w, (u32)h, (u32)(x0 - x), (u32)(y0 - y), (u32)(z0 - z),
                three))
        /* GL 1.4 3.8.8: the base level changed, over the rectangle */
        gl_tex_genmip_rect(c, t, tt.face, (u32)level, (u32)x0, (u32)y0, (u32)z0, (u32)(x1 - x0), (u32)(y1 - y0),
                           (u32)(z1 - z0));
    else
        gl_tex_genmip_drop(t, tt.face); /* a part may have landed: the levels below no longer follow */
}

void gli_TexSubImage2D(struct gl_context *c, GLenum target, GLint level, GLint x, GLint y, GLsizei w, GLsizei h,
                       GLenum format, GLenum type, const GLvoid *pixels)
{
    GL_OUTSIDE(c);
    gl_tex_subimage(c, 2, target, level, x, y, 0, w, h, 1, format, type, pixels);
}

/* ------------------------------------------------------------ entries: parameters */

/* the wraps of table 3.19: GL 1.1's two, GL 1.2's clamp to edge, GL 1.3's
 * clamp to border, GL 1.4's mirrored repeat (3.8.7; the ARB and IBM rows:
 * gl_has_mirror), each on s, t and r */
static int wrap_ok(GLenum v)
{
    return v == GL_REPEAT || v == GL_CLAMP || (v == GL_CLAMP_TO_EDGE && gl_has_edge_clamp()) ||
           (v == GL_CLAMP_TO_BORDER && gl_has_border_clamp()) || (v == GL_MIRRORED_REPEAT && gl_has_mirror());
}

static void tex_param(struct gl_context *c, GLenum target, GLenum pname, const GLfloat *v)
{
    struct gl_texobj *t;
    GLenum e = (GLenum)(GLint)v[0];
    GL_OUTSIDE(c);
    if (!(t = param_target(c, target))) return;
    switch (pname) {
    case GL_TEXTURE_MIN_FILTER:
        if (e != GL_NEAREST && e != GL_LINEAR && (e < GL_NEAREST_MIPMAP_NEAREST || e > GL_LINEAR_MIPMAP_LINEAR)) break;
        t->min_filter = e;
        goto changed;
    case GL_TEXTURE_MAG_FILTER:
        if (e != GL_NEAREST && e != GL_LINEAR) break;
        t->mag_filter = e;
        goto changed;
    case GL_TEXTURE_WRAP_S:
    case GL_TEXTURE_WRAP_T:
        if (!wrap_ok(e)) break;
        if (pname == GL_TEXTURE_WRAP_S) t->wrap_s = e;
        else t->wrap_t = e;
        goto changed;
    case GL_TEXTURE_WRAP_R:
        /* GL 1.2's third wrap mode (3.8.4): a 3D texture's r. Also with
         * GL_ARB_texture_cube_map reported alone: Unreal Tournament 2003
         * sets it to GL_CLAMP_TO_EDGE on its cube maps without asking for
         * GL 1.2. Kept and answered on the other targets, where nothing
         * wraps along r (a cube map's sampler clamps every axis) */
        if ((!cube_ext() && !gl_has_tex3d()) || !wrap_ok(e)) break;
        t->wrap_r = e;
        if (t->target == GL_TEXTURE_3D) goto changed;
        return;
    case GL_TEXTURE_BORDER_COLOR:
        t->border[0] = gl_clampf(v[0]);
        t->border[1] = gl_clampf(v[1]);
        t->border[2] = gl_clampf(v[2]);
        t->border[3] = gl_clampf(v[3]);
        goto changed;
    case GL_TEXTURE_PRIORITY:
        t->priority = gl_clampf(v[0]);  /* kept; every texture stays in VRAM */
        return;
    case GL_TEXTURE_MAX_ANISOTROPY_EXT:
        /* GL_EXT_texture_filter_anisotropic: below 1 GL_INVALID_VALUE,
         * above the maximum kept as the maximum (as Mesa's texparam.c) */
        if (!gl_caps_has_ext("GL_EXT_texture_filter_anisotropic")) break;
        if (!(v[0] >= 1.0f)) {
            gl_error(c, GL_INVALID_VALUE);
            return;
        }
        t->max_aniso = v[0] > (GLfloat)GL_ANISO_MAX ? (GLfloat)GL_ANISO_MAX : v[0];
        goto changed;
    case GL_TEXTURE_BASE_LEVEL:
    case GL_TEXTURE_MAX_LEVEL:
        /* GL_SGIS_texture_lod: the levels the texture is made of; the TIC
         * entry names them, so it is made again */
        if (!gl_has_texlod()) break;
        if (v[0] < 0.0f) {
            gl_error(c, GL_INVALID_VALUE);
            return;
        }
        if (pname == GL_TEXTURE_BASE_LEVEL) t->base_level = v[0] > 1000.0f ? 1000 : (GLint)v[0];
        else t->max_level = v[0] > 1000.0f ? 1000 : (GLint)v[0];
        if (t->tic >= 0) {              /* (its fence still guards the old entry) */
            gl_scr.tic[t->tic].obj = NULL;
            t->tic = -1;
        }
        goto changed;
    case GL_TEXTURE_MIN_LOD:
    case GL_TEXTURE_MAX_LOD:
        if (!gl_has_texlod()) break;
        if (pname == GL_TEXTURE_MIN_LOD) t->min_lod = v[0];
        else t->max_lod = v[0];
        goto changed;
    case GL_TEXTURE_LOD_BIAS:
        /* GL 1.4 3.8.4, 3.8.8: the object's bias, any value, kept as
         * given; added to the unit's and clamped where the sampler is
         * made (tsc_of). 1.4's alone: GL_EXT_texture_lod_bias has the
         * unit's only (the same enum, GL_TEXTURE_FILTER_CONTROL's) */
        if (!gl_caps_core(14)) break;
        if (gl_fui(t->lod_bias) == gl_fui(v[0])) return;
        t->lod_bias = v[0];
        goto changed;
    case GL_GENERATE_MIPMAP:
        /* GL 1.4 3.8.4, 3.8.8 (GL_SGIS_generate_mipmap's row:
         * gl_has_genmip): a boolean, any value that rounds to an integer
         * other than 0 GL_TRUE (Mesa's texparam.c); the next change of the
         * base level generates the levels below it (genmip.c). Nothing a
         * draw reads changes */
        if (!gl_has_genmip()) break;
        t->gen_mipmap = (GLboolean)(v[0] >= 0.5f || v[0] <= -0.5f ? GL_TRUE : GL_FALSE);
        return;
    case GL_DEPTH_TEXTURE_MODE:
        /* GL 1.4 3.8.5 (GL_ARB_depth_texture, GL_SGIX_depth_texture:
         * gl_has_depth_tex): kept on every target, the swizzle of a depth
         * texture's TIC entry (tic_fmt) and its base format to the
         * environment (gl_tex_validate's unit_base) */
        if (!gl_has_depth_tex()) break;
        if (e != GL_LUMINANCE && e != GL_INTENSITY && e != GL_ALPHA) break;
        if (t->depth_mode == e) return;
        t->depth_mode = e;
        if (t->tic >= 0 && t->chain_hw == GL_TH_Z32F) {     /* the entry names the old swizzle */
            gl_scr.tic[t->tic].obj = NULL;
            t->tic = -1;
        }
        goto changed;
    case GL_TEXTURE_COMPARE_MODE:
        /* GL 1.4 3.8.14 (GL_ARB_shadow: gl_has_shadow): kept on every
         * target, in effect on a depth texture (tsc_of, gl_tex_validate) */
        if (!gl_has_shadow()) break;
        if (e != GL_NONE && e != GL_COMPARE_R_TO_TEXTURE) break;
        if (t->compare_mode == e) return;
        t->compare_mode = e;
        goto changed;
    case GL_TEXTURE_COMPARE_FUNC:
        /* 1.4's two functions (the plan's D8; table 3.19: GL_LEQUAL,
         * GL_GEQUAL): the other six are GL_EXT_shadow_funcs' and 1.5's */
        if (!gl_has_shadow()) break;
        if (e != GL_LEQUAL && e != GL_GEQUAL) break;
        if (t->compare_func == e) return;
        t->compare_func = e;
        goto changed;
    case GL_TEXTURE_COMPARE_SGIX:
        /* GL_SGIX_shadow (gl_has_sgix_shadow): a boolean, the compare mode
         * under another name (true: GL_COMPARE_R_TO_TEXTURE), any value
         * that rounds to an integer other than 0 true, as
         * GL_GENERATE_MIPMAP */
        if (!gl_has_sgix_shadow()) break;
        e = v[0] >= 0.5f || v[0] <= -0.5f ? GL_COMPARE_R_TO_TEXTURE : GL_NONE;
        if (t->compare_mode == e) return;
        t->compare_mode = e;
        goto changed;
    case GL_TEXTURE_COMPARE_OPERATOR_SGIX:
        /* the compare function under another name: GL_TEXTURE_LEQUAL_R_SGIX
         * is "R <= texture", GL_LEQUAL (GL_ARB_shadow's issue 2: the name
         * reads the other way round, the hardware compared so), _GEQUAL_R
         * GL_GEQUAL; another value GL_INVALID_OPERATION (the extension's
         * Errors) */
        if (!gl_has_sgix_shadow()) break;
        if (e != GL_TEXTURE_LEQUAL_R_SGIX && e != GL_TEXTURE_GEQUAL_R_SGIX) {
            gl_error_why(c, GL_INVALID_OPERATION, "GL_TEXTURE_COMPARE_OPERATOR_SGIX %x", e);
            return;
        }
        e = e == GL_TEXTURE_LEQUAL_R_SGIX ? GL_LEQUAL : GL_GEQUAL;
        if (t->compare_func == e) return;
        t->compare_func = e;
        goto changed;
    }
    gl_error_enum(c, pname, e);
    return;
changed:
    t->version++;
    t->pver++;
}

/* the scalar forms take one value; GL_TEXTURE_BORDER_COLOR has four */
static int scalar_pname(GLenum pname)
{
    return pname != GL_TEXTURE_BORDER_COLOR;
}

void gli_TexParameterf(struct gl_context *c, GLenum target, GLenum pname, GLfloat param)
{
    GLfloat v[4];
    if (!scalar_pname(pname)) {
        GL_OUTSIDE(c);
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
    v[0] = param;
    v[1] = v[2] = v[3] = 0.0f;
    tex_param(c, target, pname, v);
}

void gli_TexParameteri(struct gl_context *c, GLenum target, GLenum pname, GLint param)
{
    gli_TexParameterf(c, target, pname, (GLfloat)param);
}

void gli_TexParameterfv(struct gl_context *c, GLenum target, GLenum pname, const GLfloat *params)
{
    GLfloat v[4];
    if (!params) return;
    v[0] = params[0];
    v[1] = v[2] = v[3] = 0.0f;
    if (!scalar_pname(pname)) {
        v[1] = params[1];
        v[2] = params[2];
        v[3] = params[3];
    }
    tex_param(c, target, pname, v);
}

void gli_TexParameteriv(struct gl_context *c, GLenum target, GLenum pname, const GLint *params)
{
    GLfloat v[4];
    if (!params) return;
    if (scalar_pname(pname)) {
        v[0] = (GLfloat)params[0];
        v[1] = v[2] = v[3] = 0.0f;
    } else {                            /* a colour: integers onto [-1, 1] (table 2.6) */
        v[0] = GL_NI(params[0]);
        v[1] = GL_NI(params[1]);
        v[2] = GL_NI(params[2]);
        v[3] = GL_NI(params[3]);
    }
    tex_param(c, target, pname, v);
}

/* glGetTexParameter (6.1.3, table 6.15) of the bound 1D, 2D or 3D
 * texture (or cube map): the parameters tex.c keeps; GL_TEXTURE_RESIDENT is true (every
 * texture stays in VRAM) */
static int tex_param_get(struct gl_context *c, GLenum target, GLenum pname, GLfloat *v, int *n, int *is_enum)
{
    struct gl_texobj *t;
    if (c->in_begin) {
        gl_error(c, GL_INVALID_OPERATION);
        return 0;
    }
    if (!(t = param_target(c, target))) return 0;
    *n = 1;
    *is_enum = 1;
    switch (pname) {
    case GL_TEXTURE_MIN_FILTER: v[0] = (GLfloat)t->min_filter; return 1;
    case GL_TEXTURE_MAG_FILTER: v[0] = (GLfloat)t->mag_filter; return 1;
    case GL_TEXTURE_WRAP_S: v[0] = (GLfloat)t->wrap_s; return 1;
    case GL_TEXTURE_WRAP_T: v[0] = (GLfloat)t->wrap_t; return 1;
    case GL_TEXTURE_WRAP_R:
        if (!cube_ext() && !gl_has_tex3d()) break;
        v[0] = (GLfloat)t->wrap_r;
        return 1;
    case GL_TEXTURE_RESIDENT: v[0] = 1.0f; return 1;
    case GL_TEXTURE_PRIORITY: v[0] = t->priority; *is_enum = 0; return 1;
    case GL_TEXTURE_BORDER_COLOR:
        memcpy(v, t->border, sizeof t->border);
        *n = 4;
        *is_enum = 0;
        return 1;
    case GL_TEXTURE_MAX_ANISOTROPY_EXT:
        if (!gl_caps_has_ext("GL_EXT_texture_filter_anisotropic")) break;
        v[0] = t->max_aniso;
        *is_enum = 0;
        return 1;
    case GL_TEXTURE_BASE_LEVEL:
    case GL_TEXTURE_MAX_LEVEL:
    case GL_TEXTURE_MIN_LOD:
    case GL_TEXTURE_MAX_LOD:
        if (!gl_has_texlod()) break;
        v[0] = pname == GL_TEXTURE_BASE_LEVEL ? (GLfloat)t->base_level : pname == GL_TEXTURE_MAX_LEVEL ? (GLfloat)t->max_level
             : pname == GL_TEXTURE_MIN_LOD ? t->min_lod : t->max_lod;
        *is_enum = 0;
        return 1;
    case GL_TEXTURE_LOD_BIAS:           /* GL 1.4 (table 6.15): as given */
        if (!gl_caps_core(14)) break;
        v[0] = t->lod_bias;
        *is_enum = 0;
        return 1;
    case GL_GENERATE_MIPMAP:            /* GL 1.4 (table 6.15): a boolean */
        if (!gl_has_genmip()) break;
        v[0] = t->gen_mipmap ? 1.0f : 0.0f;
        return 1;
    case GL_DEPTH_TEXTURE_MODE:         /* GL 1.4 (table 6.15): enums */
        if (!gl_has_depth_tex()) break;
        v[0] = (GLfloat)t->depth_mode;
        return 1;
    case GL_TEXTURE_COMPARE_MODE:
    case GL_TEXTURE_COMPARE_FUNC:
        if (!gl_has_shadow()) break;
        v[0] = (GLfloat)(pname == GL_TEXTURE_COMPARE_MODE ? t->compare_mode : t->compare_func);
        return 1;
    case GL_TEXTURE_COMPARE_SGIX:       /* GL_SGIX_shadow: the same two fields, a boolean and an operator */
    case GL_TEXTURE_COMPARE_OPERATOR_SGIX:
        if (!gl_has_sgix_shadow()) break;
        if (pname == GL_TEXTURE_COMPARE_SGIX) v[0] = t->compare_mode == GL_COMPARE_R_TO_TEXTURE ? 1.0f : 0.0f;
        else v[0] = (GLfloat)(t->compare_func == GL_GEQUAL ? GL_TEXTURE_GEQUAL_R_SGIX : GL_TEXTURE_LEQUAL_R_SGIX);
        return 1;
    }
    gl_error(c, GL_INVALID_ENUM);
    return 0;
}

void gli_GetTexParameterfv(struct gl_context *c, GLenum target, GLenum pname, GLfloat *params)
{
    GLfloat v[4];
    int n, e, i;
    if (!params || !tex_param_get(c, target, pname, v, &n, &e)) return;
    for (i = 0; i < n; i++) params[i] = v[i];
}

void gli_GetTexParameteriv(struct gl_context *c, GLenum target, GLenum pname, GLint *params)
{
    GLfloat v[4];
    int n, e, i;
    if (!params || !tex_param_get(c, target, pname, v, &n, &e)) return;
    for (i = 0; i < n; i++) {
        if (e) {
            params[i] = (GLint)v[i];
        } else if (n == 4) {            /* a colour: [0, 1] onto the whole integer range (6.1.2) */
            GLdouble d = (GLdouble)v[i] * 2147483647.0;
            params[i] = d >= 2147483647.0 ? 2147483647 : (GLint)(d < 0 ? d - 0.5 : d + 0.5);
        } else {                        /* rounded to the nearest integer */
            params[i] = (GLint)(v[i] < 0 ? v[i] - 0.5f : v[i] + 0.5f);
        }
    }
}

/* ------------------------------------------------------------ entries: the environment */

/* GL_EXT_texture_env_combine and GL_ARB_texture_env_combine are one
 * implementation (the ARB one adds GL_SUBTRACT and lifts the EXT one's
 * limits on the operands, which are not enforced here: with both reported
 * a program cannot tell); GL_NV_texture_env_combine4 adds the mode, the
 * fourth source and operand, and GL_ZERO and GL_TEXTUREn_ARB as sources;
 * GL 1.3 (and GL_ARB_texture_env_dot3, gl_has_dot3) GL_DOT3_RGB and
 * GL_DOT3_RGBA as GL_COMBINE_RGB's functions, not GL_COMBINE_ALPHA's
 * (3.8.12: table 3.24 lists them for the RGB function only) */
static int has_combine(void)
{
    return gl_has_combine();
}

static int has_combine4(void)
{
    return gl_caps_has_ext("GL_NV_texture_env_combine4");
}

/* where a combine parameter lives: 0 if pname is none; *kind 0 a function,
 * 1 a source, 2 a colour operand, 3 an alpha operand, 4 a scale */
static void *combine_param(struct gl_combine *cb, GLenum pname, int *kind)
{
    u32 n = has_combine4() ? 4u : 3u;
    if (pname == GL_COMBINE_RGB) { *kind = 0; return &cb->rgb; }
    if (pname == GL_COMBINE_ALPHA) { *kind = 0; return &cb->alpha; }
    if (pname >= GL_SOURCE0_RGB && pname < GL_SOURCE0_RGB + n) { *kind = 1; return &cb->src_rgb[pname - GL_SOURCE0_RGB]; }
    if (pname >= GL_SOURCE0_ALPHA && pname < GL_SOURCE0_ALPHA + n) { *kind = 1; return &cb->src_alpha[pname - GL_SOURCE0_ALPHA]; }
    if (pname >= GL_OPERAND0_RGB && pname < GL_OPERAND0_RGB + n) { *kind = 2; return &cb->op_rgb[pname - GL_OPERAND0_RGB]; }
    if (pname >= GL_OPERAND0_ALPHA && pname < GL_OPERAND0_ALPHA + n) { *kind = 3; return &cb->op_alpha[pname - GL_OPERAND0_ALPHA]; }
    if (pname == GL_RGB_SCALE) { *kind = 4; return &cb->rgb_shift; }
    if (pname == GL_ALPHA_SCALE) { *kind = 4; return &cb->alpha_shift; }
    return NULL;
}

static int combine_value_ok(GLenum pname, int kind, GLenum e)
{
    switch (kind) {
    case 0:
        return e == GL_REPLACE || e == GL_MODULATE || e == GL_ADD || e == GL_ADD_SIGNED || e == GL_INTERPOLATE ||
               (e == GL_SUBTRACT && (gl_caps_has_ext("GL_ARB_texture_env_combine") || gl_caps_core(13))) ||
               ((e == GL_DOT3_RGB || e == GL_DOT3_RGBA) && pname == GL_COMBINE_RGB && gl_has_dot3());
    case 1:
        /* a unit's texture GL_TEXTUREn (n below GL_MAX_TEXTURE_UNITS) by
         * combine4 or GL 1.4's crossbar (3.8.13; GL_ARB_texture_env_crossbar:
         * gl_has_crossbar), GL_ZERO by combine4 alone */
        return e == GL_TEXTURE || e == GL_CONSTANT || e == GL_PRIMARY_COLOR || e == GL_PREVIOUS ||
               (has_combine4() && e == GL_ZERO) ||
               ((has_combine4() || gl_has_crossbar()) && e >= GL_TEXTURE0_ARB && e < GL_TEXTURE0_ARB + gl_units());
    case 2:
        return e == GL_SRC_COLOR || e == GL_ONE_MINUS_SRC_COLOR || e == GL_SRC_ALPHA || e == GL_ONE_MINUS_SRC_ALPHA;
    default:
        return e == GL_SRC_ALPHA || e == GL_ONE_MINUS_SRC_ALPHA;
    }
}

static void tex_env(struct gl_context *c, GLenum target, GLenum pname, const GLfloat *v)
{
    GLenum e = (GLenum)(GLint)v[0];
    GL_OUTSIDE(c);
    /* GL_EXT_texture_lod_bias: the unit's bias, added to the level of
     * detail of whatever texture the unit samples (the TSC entry, tsc_of) */
    if (target == GL_TEXTURE_FILTER_CONTROL_EXT && gl_has_lod_bias()) {
        if (pname != GL_TEXTURE_LOD_BIAS_EXT) {
            gl_error(c, GL_INVALID_ENUM);
            return;
        }
        if (gl_fui(c->lod_bias[c->active_unit]) != gl_fui(v[0])) c->dirty |= GL_D_TEX;
        c->lod_bias[c->active_unit] = v[0];
        return;
    }
    if (target != GL_TEXTURE_ENV) {
        gl_error_enum(c, target, pname);
        return;
    }
    if (pname == GL_TEXTURE_ENV_MODE) {
        if (e != GL_MODULATE && e != GL_DECAL && e != GL_BLEND && e != GL_REPLACE &&
            !(e == GL_ADD && gl_has_envadd()) &&
            !(e == GL_COMBINE && has_combine()) && !(e == GL_COMBINE4_NV && has_combine4())) {
            gl_error_enum(c, pname, e);
            return;
        }
        if (c->env_mode[c->active_unit] != e) c->dirty |= GL_D_PROG;
        c->env_mode[c->active_unit] = e;
        return;
    }
    if (pname == GL_TEXTURE_ENV_COLOR) {
        c->env_color[c->active_unit][0] = gl_clampf(v[0]);
        c->env_color[c->active_unit][1] = gl_clampf(v[1]);
        c->env_color[c->active_unit][2] = gl_clampf(v[2]);
        c->env_color[c->active_unit][3] = gl_clampf(v[3]);
        c->dirty |= GL_D_PSCONST;
        return;
    }
    if (has_combine()) {
        int kind;
        void *p = combine_param(&c->comb[c->active_unit], pname, &kind);
        if (p && kind == 4) {           /* 1.0, 2.0 or 4.0; anything else GL_INVALID_VALUE */
            u8 sh = (u8)(v[0] == 1.0f ? 0 : v[0] == 2.0f ? 1 : v[0] == 4.0f ? 2 : 3);
            if (sh == 3) {
                gl_error(c, GL_INVALID_VALUE);
                return;
            }
            if (*(u8 *)p != sh) c->dirty |= GL_D_PROG;
            *(u8 *)p = sh;
            return;
        }
        if (p) {
            if (!combine_value_ok(pname, kind, e)) {
                gl_error(c, GL_INVALID_ENUM);
                return;
            }
            if (*(GLenum *)p != e) c->dirty |= GL_D_PROG;
            *(GLenum *)p = e;
            return;
        }
    }
    gl_error_enum(c, pname, e);
}

/* glGetTexEnv (6.1.3, table 6.17 with the extensions' additions): the
 * values as floats, n of them; *is_enum 1: an enumerated value, 0: a
 * number, 2: a colour */
static int tex_env_get(struct gl_context *c, GLenum target, GLenum pname, GLfloat *v, int *n, int *is_enum)
{
    u32 u = c->active_unit;
    if (c->in_begin) {
        gl_error(c, GL_INVALID_OPERATION);
        return 0;
    }
    *n = 1;
    *is_enum = 1;
    if (target == GL_TEXTURE_FILTER_CONTROL_EXT && gl_has_lod_bias()) {
        if (pname == GL_TEXTURE_LOD_BIAS_EXT) {
            v[0] = c->lod_bias[u];
            *is_enum = 0;
            return 1;
        }
    } else if (target == GL_TEXTURE_ENV) {
        if (pname == GL_TEXTURE_ENV_MODE) {
            v[0] = (GLfloat)c->env_mode[u];
            return 1;
        }
        if (pname == GL_TEXTURE_ENV_COLOR) {
            memcpy(v, c->env_color[u], sizeof c->env_color[u]);
            *n = 4;
            *is_enum = 2;
            return 1;
        }
        if (has_combine()) {
            int kind;
            void *p = combine_param(&c->comb[u], pname, &kind);
            if (p && kind == 4) {
                v[0] = (GLfloat)(1u << *(u8 *)p);
                *is_enum = 0;
                return 1;
            }
            if (p) {
                v[0] = (GLfloat)*(GLenum *)p;
                return 1;
            }
        }
    }
    gl_error(c, GL_INVALID_ENUM);
    return 0;
}

void gli_GetTexEnvfv(struct gl_context *c, GLenum target, GLenum pname, GLfloat *params)
{
    GLfloat v[4];
    int n, e, i;
    if (!params || !tex_env_get(c, target, pname, v, &n, &e)) return;
    for (i = 0; i < n; i++) params[i] = v[i];
}

void gli_GetTexEnviv(struct gl_context *c, GLenum target, GLenum pname, GLint *params)
{
    GLfloat v[4];
    int n, e, i;
    if (!params || !tex_env_get(c, target, pname, v, &n, &e)) return;
    for (i = 0; i < n; i++) {
        if (e == 1) {
            params[i] = (GLint)v[i];
        } else if (e == 2) {            /* a colour: [0, 1] onto the whole integer range (6.1.2) */
            GLdouble d = (GLdouble)v[i] * 2147483647.0;
            params[i] = d >= 2147483647.0 ? 2147483647 : (GLint)(d < 0 ? d - 0.5 : d + 0.5);
        } else {                        /* rounded to the nearest integer */
            params[i] = (GLint)(v[i] < 0 ? v[i] - 0.5f : v[i] + 0.5f);
        }
    }
}

void gli_TexEnvf(struct gl_context *c, GLenum target, GLenum pname, GLfloat param)
{
    GLfloat v[4];
    if (pname == GL_TEXTURE_ENV_COLOR) {    /* four values: the vector forms only */
        GL_OUTSIDE(c);
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
    v[0] = param;
    v[1] = v[2] = v[3] = 0.0f;
    tex_env(c, target, pname, v);
}

void gli_TexEnvi(struct gl_context *c, GLenum target, GLenum pname, GLint param)
{
    gli_TexEnvf(c, target, pname, (GLfloat)param);
}

void gli_TexEnvfv(struct gl_context *c, GLenum target, GLenum pname, const GLfloat *params)
{
    GLfloat v[4];
    if (!params) return;
    v[0] = params[0];
    v[1] = v[2] = v[3] = 0.0f;
    if (pname == GL_TEXTURE_ENV_COLOR) {
        v[1] = params[1];
        v[2] = params[2];
        v[3] = params[3];
    }
    tex_env(c, target, pname, v);
}

void gli_TexEnviv(struct gl_context *c, GLenum target, GLenum pname, const GLint *params)
{
    GLfloat v[4];
    if (!params) return;
    if (pname == GL_TEXTURE_ENV_COLOR) {
        v[0] = GL_NI(params[0]);
        v[1] = GL_NI(params[1]);
        v[2] = GL_NI(params[2]);
        v[3] = GL_NI(params[3]);
    } else {
        v[0] = (GLfloat)params[0];
        v[1] = v[2] = v[3] = 0.0f;
    }
    tex_env(c, target, pname, v);
}

/* GL 1.1 table 3.11 (and GL_EXT_texture_env_add's) as Direct3D stage
 * operations: Cf and Af are CURRENT (the fragment's colour at unit 0, the
 * previous unit's result after it), Ct and At TEXTURE as the TIC's
 * swizzle delivers it ((L, L, L, 1), (0, 0, 0, A), (I, I, I, I), (L, L, L,
 * A), (R, G, B, 1)), Cc the environment colour as the stage's CONSTANT.
 * DECAL on the formats it leaves undefined keeps the fragment. */
void gl_tex_env_stage(GLenum mode, u32 base, struct ff_tss *t)
{
    enum { KEEP, TEX, MOD, LERP, ADD, DECAL };
    u32 col = KEEP, alp = KEEP;
    int has_c = base == GL_BASE_RGB || base == GL_BASE_RGBA || base == GL_BASE_LUMINANCE ||
                base == GL_BASE_LUMINANCE_ALPHA || base == GL_BASE_INTENSITY;
    int has_a = base == GL_BASE_ALPHA || base == GL_BASE_RGBA || base == GL_BASE_LUMINANCE_ALPHA ||
                base == GL_BASE_INTENSITY;
    switch (mode) {
    case GL_REPLACE:
        col = has_c ? TEX : KEEP;
        alp = has_a ? TEX : KEEP;
        break;
    case GL_DECAL:
        if (base == GL_BASE_RGB) col = TEX;
        else if (base == GL_BASE_RGBA) col = DECAL;
        break;
    case GL_BLEND:
        col = has_c ? LERP : KEEP;
        alp = base == GL_BASE_INTENSITY ? LERP : has_a ? MOD : KEEP;
        break;
    case GL_ADD:
        col = has_c ? ADD : KEEP;
        alp = base == GL_BASE_INTENSITY ? ADD : has_a ? MOD : KEEP;
        break;
    default:                            /* GL_MODULATE */
        col = has_c ? MOD : KEEP;
        alp = has_a ? MOD : KEEP;
        break;
    }
    t->colorarg0 = t->alphaarg0 = FF_D3DTA_CURRENT;
    t->colorarg1 = t->alphaarg1 = FF_D3DTA_TEXTURE;
    t->colorarg2 = t->alphaarg2 = FF_D3DTA_CURRENT;
    switch (col) {
    case KEEP: t->colorop = FF_D3DTOP_SELECTARG2; break;
    case TEX: t->colorop = FF_D3DTOP_SELECTARG1; break;
    case MOD: t->colorop = FF_D3DTOP_MODULATE; break;
    case ADD: t->colorop = FF_D3DTOP_ADD; break;
    case DECAL: t->colorop = FF_D3DTOP_BLENDTEXTUREALPHA; break;   /* Ct At + Cf (1 - At) */
    default:                            /* LERP: Ct Cc + (1 - Ct) Cf */
        t->colorop = FF_D3DTOP_LERP;
        t->colorarg0 = FF_D3DTA_TEXTURE;
        t->colorarg1 = FF_D3DTA_CONSTANT;
        t->colorarg2 = FF_D3DTA_CURRENT;
        break;
    }
    switch (alp) {
    case KEEP: t->alphaop = FF_D3DTOP_SELECTARG2; break;
    case TEX: t->alphaop = FF_D3DTOP_SELECTARG1; break;
    case ADD: t->alphaop = FF_D3DTOP_ADD; break;
    case LERP:
        t->alphaop = FF_D3DTOP_LERP;
        t->alphaarg0 = FF_D3DTA_TEXTURE;
        t->alphaarg1 = FF_D3DTA_CONSTANT;
        t->alphaarg2 = FF_D3DTA_CURRENT;
        break;
    default: t->alphaop = FF_D3DTOP_MODULATE; break;
    }
}

/* One argument of a combine function: the source as the stage argument
 * (GL_PREVIOUS is CURRENT: the fragment's colour at unit 0, 3.8.10;
 * GL_PRIMARY_COLOR the interpolated colour, DIFFUSE; GL_CONSTANT the
 * unit's environment colour, the stage's CONSTANT; GL_TEXTUREn_ARB another
 * unit's texture), the operand as its modifiers: GL_ONE_MINUS_* the
 * complement, a colour argument taken from the alpha (GL_SRC_ALPHA,
 * GL_ONE_MINUS_SRC_ALPHA) the alpha replicated. An alpha argument is the
 * source's alpha as it is. */
static u32 combine_arg(GLenum src, GLenum operand, u32 unit, int alpha)
{
    u32 a;
    switch (src) {
    case GL_TEXTURE: a = FF_D3DTA_TEXTURE; break;
    case GL_CONSTANT: a = FF_D3DTA_CONSTANT; break;
    case GL_PRIMARY_COLOR: a = FF_D3DTA_DIFFUSE; break;
    case GL_ZERO: a = FF_TA_GL_ZERO; break;
    case GL_PREVIOUS: a = FF_D3DTA_CURRENT; break;
    default:                            /* GL_TEXTUREn_ARB */
        a = src - GL_TEXTURE0_ARB == unit ? (u32)FF_D3DTA_TEXTURE : FF_TA_GL_TEX0 + (src - GL_TEXTURE0_ARB);
        break;
    }
    if (operand == GL_ONE_MINUS_SRC_COLOR || operand == GL_ONE_MINUS_SRC_ALPHA) a |= FF_D3DTA_COMPLEMENT;
    if (!alpha && (operand == GL_SRC_ALPHA || operand == GL_ONE_MINUS_SRC_ALPHA)) a |= FF_D3DTA_ALPHAREPLICATE;
    return a;
}

/* One combine function with its scale 2^shift as a stage operation
 * (GL_ARB_texture_env_combine's table; GL_NV_texture_env_combine4's for
 * GL_ADD and GL_ADD_SIGNED when four is set; GL 1.3's table 3.24 for the
 * dot3 functions). a[] are GL's Arg0..Arg3. Direct3D has the operation
 * for every function at scale 1, for GL_MODULATE at 2 and 4 and for
 * GL_ADD_SIGNED at 2; the other scales are the stage's shift (keys.h), and
 * combine4's two sums of products are the generators' OpenGL operations.
 * GL_DOT3_RGBA is Direct3D's DOTPRODUCT3 (the dot product in all four
 * components), GL_DOT3_RGB the generators' FF_TOP_GL_DOT3RGB (the colour
 * only). arg[] are the stage's arg0..arg3. */
static void combine_op(GLenum func, const u32 *a, u32 shift, int four, u32 *op, u32 *arg, u32 *sh)
{
    arg[0] = arg[1] = arg[2] = arg[3] = FF_D3DTA_CURRENT;
    *sh = shift;
    switch (func) {
    case GL_REPLACE:                    /* Arg0 */
        *op = FF_D3DTOP_SELECTARG1;
        arg[1] = a[0];
        break;
    case GL_ADD:
        if (four) {                     /* Arg0 Arg1 + Arg2 Arg3 */
            *op = FF_TOP_GL_ADD4;
            arg[0] = a[0]; arg[1] = a[1]; arg[2] = a[2]; arg[3] = a[3];
        } else {                        /* Arg0 + Arg1 */
            *op = FF_D3DTOP_ADD;
            arg[1] = a[0]; arg[2] = a[1];
        }
        break;
    case GL_ADD_SIGNED:
        if (four) {                     /* Arg0 Arg1 + Arg2 Arg3 - 0.5 */
            *op = FF_TOP_GL_ADD4SIGNED;
            arg[0] = a[0]; arg[1] = a[1]; arg[2] = a[2]; arg[3] = a[3];
        } else {                        /* Arg0 + Arg1 - 0.5 */
            *op = shift == 1 ? FF_D3DTOP_ADDSIGNED2X : FF_D3DTOP_ADDSIGNED;
            if (shift == 1) *sh = 0;
            arg[1] = a[0]; arg[2] = a[1];
        }
        break;
    case GL_SUBTRACT:                   /* Arg0 - Arg1 */
        *op = FF_D3DTOP_SUBTRACT;
        arg[1] = a[0]; arg[2] = a[1];
        break;
    case GL_INTERPOLATE:                /* Arg0 Arg2 + Arg1 (1 - Arg2): LERP's arg0 arg1 + (1 - arg0) arg2 */
        *op = FF_D3DTOP_LERP;
        arg[0] = a[2]; arg[1] = a[0]; arg[2] = a[1];
        break;
    case GL_DOT3_RGB:                   /* 4 ((Arg0r - 0.5)(Arg1r - 0.5) + ... b): DOTPRODUCT3's arg1, arg2 */
    case GL_DOT3_RGBA:
        *op = func == GL_DOT3_RGB ? FF_TOP_GL_DOT3RGB : FF_D3DTOP_DOTPRODUCT3;
        arg[1] = a[0]; arg[2] = a[1];
        break;
    default:                            /* GL_MODULATE: Arg0 Arg1 */
        *op = shift == 1 ? FF_D3DTOP_MODULATE2X : shift == 2 ? FF_D3DTOP_MODULATE4X : FF_D3DTOP_MODULATE;
        *sh = 0;
        arg[1] = a[0]; arg[2] = a[1];
        break;
    }
}

void gl_tex_combine_stage(GLenum mode, const struct gl_combine *cb, u32 unit, struct ff_tss *t)
{
    u32 a[4], arg[4], i;
    int four = mode == GL_COMBINE4_NV;
    t->gl = 1;
    for (i = 0; i < 4; i++) a[i] = combine_arg(cb->src_rgb[i], cb->op_rgb[i], unit, 0);
    combine_op(cb->rgb, a, cb->rgb_shift, four, &t->colorop, arg, &t->colorshift);
    t->colorarg0 = arg[0]; t->colorarg1 = arg[1]; t->colorarg2 = arg[2]; t->colorarg3 = arg[3];
    if (cb->rgb == GL_DOT3_RGBA) {
        /* "The result generated from COMBINE_ALPHA is ignored for
         * DOT3_RGBA" (1.3 table 3.24): the alpha is the colour's dot
         * product, multiplied by GL_ALPHA_SCALE ("The RGB and ALPHA
         * results of the texture function are then multiplied by the
         * values of RGB_SCALE and ALPHA_SCALE, respectively", 3.8.12; Mesa
         * ff_fragment_shader.c: only the EXT form drops both scales) */
        t->alphaop = t->colorop;
        t->alphaarg0 = arg[0]; t->alphaarg1 = arg[1]; t->alphaarg2 = arg[2]; t->alphaarg3 = arg[3];
        t->alphashift = cb->alpha_shift;
        return;
    }
    for (i = 0; i < 4; i++) a[i] = combine_arg(cb->src_alpha[i], cb->op_alpha[i], unit, 1);
    combine_op(cb->alpha, a, cb->alpha_shift, four, &t->alphaop, arg, &t->alphashift);
    t->alphaarg0 = arg[0]; t->alphaarg1 = arg[1]; t->alphaarg2 = arg[2]; t->alphaarg3 = arg[3];
}

/* ------------------------------------------------------------ the draw's entries */

/* a TIC entry for t: the clock hand's next one that no queued work reads */
static s32 tic_take(struct gl_texobj *t)
{
    u32 i, k, round;
    for (round = 0; round < 2; round++) {
        for (i = 0; i < GL_TIC_N; i++) {
            struct gl_tic_slot *s;
            k = (gl_scr.tic_hand + i) % GL_TIC_N;
            s = &gl_scr.tic[k];
            if (s->batch == gl_scr.batch) continue;                 /* bound in the batch not yet kicked */
            if (s->seq && !gl_scr.os.passed(gl_scr.os.ctx, s->seq)) continue;
            if (s->obj) s->obj->tic = -1;
            s->obj = t;
            gl_scr.tic_hand = (k + 1) % GL_TIC_N;
            return (s32)k;
        }
        if (gl_idle()) return -1;       /* none left: everything queued is done after this */
    }
    return -1;
}

static void tic_write(u32 k, const struct gl_texobj *t)
{
    const struct g3d_tex_fmt *f = tic_fmt(t);
    u32 *e = (u32 *)((u8 *)gl_scr.txc.cpu + k * 32);
    struct g3d_tex_level l0;
    struct g3d_tic d;
    gl_tex_level_of(t, 0, 0, &l0);      /* a 3D level's tile mode with its depth bits */
    d.tic0 = f->tic0;
    d.addr = t->bo.gpu;
    d.target = t->target == GL_TEXTURE_CUBE_MAP_ARB ? G3D_TEX_CUBE : t->target == GL_TEXTURE_3D ? G3D_TEX_3D : G3D_TEX_2D;
    d.tile_mode = l0.tile_mode;
    d.width = t->w0;
    d.height = t->h0;
    d.depth = t->target == GL_TEXTURE_3D ? t->d0 : 1u;
    d.levels = t->nlvl;
    g3d_tic_entry(e, &d);
    /* GL_SGIS_texture_lod: the view's first and last level (Mesa
     * nv50_tex.c: tic[7] = last << 4 | first; word 5 keeps the chain's
     * last). The level of detail then counts from the first */
    e[7] = last_level(t) << 4 | ((u32)t->base_level <= last_level(t) ? (u32)t->base_level : last_level(t));
    (void)*(volatile u32 *)&e[7];
    gl_scr.tex_flush = 1;
}

static u32 wrap_hw(GLenum w)
{
    if (w == GL_REPEAT) return G3D_WRAP_REPEAT;
    /* GL 1.4 3.8.7: mirror(f), then clamped as GL_CLAMP_TO_EDGE: the
     * sampler's MIRROR (Mesa nv50_tsc_wrap_mode: PIPE_TEX_WRAP_MIRROR_REPEAT;
     * the HAL's D3DTADDRESS_MIRROR, docs/hw/3d.md "Coordinates") */
    if (w == GL_MIRRORED_REPEAT) return G3D_WRAP_MIRROR;
    if (w == GL_CLAMP && (gl_scr.options & GL_OPT_CLAMP_SPEC)) return G3D_WRAP_CLAMP_GL;
    if (w == GL_CLAMP_TO_BORDER) return G3D_WRAP_BORDER;   /* GL 1.3 3.8.5: the border colour outside */
    return G3D_WRAP_EDGE;               /* GL_CLAMP by the plan's D3, GL_CLAMP_TO_EDGE */
}

/* GL_TEXTURE_BORDER_COLOR as the TSC entry of a texture stored as th
 * takes it (G3D_WRAP_BORDER, G3D_WRAP_CLAMP_GL): the colour is
 * "interpreted to match the texture's internal format in a manner
 * consistent with table 3.15" (1.3 3.8.7), so a texture samples the
 * components its base format keeps of it, as table 3.21 makes the source
 * colour of them: alpha (0, 0, 0, A), luminance (R, R, R, 1), intensity
 * (R, R, R, R), luminance-alpha (R, R, R, A), RGB (R, G, B, 1). The entry
 * holds that colour, the one the program is to see, as Mesa's state
 * tracker sends it to nv50 (st_atom_sampler.c: st_translate_color by the
 * base format under PIPE_QUIRK_TEXTURE_BORDER_COLOR_SWIZZLE_NV50). The
 * card takes each component a TIC swizzle reads from the border colour at
 * the first channel that reads it, so the colour as given would sample
 * the same through the one- and two-byte storages' swizzles
 * (docs/hw/3d.md "Border colour", M5); this form does not depend on it.
 * A depth texture's border depth is the colour's R (GL 1.4 3.8.7), in all
 * four components: the card takes it at the first output channel that
 * reads R, x under the luminance and intensity swizzles, w under alpha
 * (docs/hw/3d.md "Depth compare"), and compares it as a texel */
static void border_hw(u32 th, const GLfloat *b, float *o)
{
    switch (th) {
    case GL_TH_Z32F: o[0] = o[1] = o[2] = o[3] = b[0]; break;
    case GL_TH_A8: o[0] = o[1] = o[2] = 0.0f; o[3] = b[3]; break;
    case GL_TH_L8: o[0] = o[1] = o[2] = b[0]; o[3] = 1.0f; break;
    case GL_TH_I8: o[0] = o[1] = o[2] = o[3] = b[0]; break;
    case GL_TH_LA8: o[0] = o[1] = o[2] = b[0]; o[3] = b[3]; break;
    case GL_TH_RGBX8: case GL_TH_DXT1_RGB: o[0] = b[0]; o[1] = b[1]; o[2] = b[2]; o[3] = 1.0f; break;
    default: o[0] = b[0]; o[1] = b[1]; o[2] = b[2]; o[3] = b[3]; break;     /* RGBA8 and RGBA DXT1, DXT3, DXT5 */
    }
}

/* The anisotropy of t's sampler (GL_EXT_texture_filter_anisotropic):
 * the texture's GL_TEXTURE_MAX_ANISOTROPY_EXT, raised to the driver's
 * forced level (the tab's aniso, as the HAL's texmap.h rule: an
 * application's higher value stays), both only on a linear minification
 * (GL_LINEAR, GL_LINEAR_MIPMAP_*): point minification is left alone
 * (pixel art, fonts, lookup tables), which the extension's "should"
 * allows. g3d_tsc_entry takes the levels the TSC has (1, 2, 4, 6, 8, 12,
 * 16; between them the one below) */
static u32 aniso_of(const struct gl_texobj *t)
{
    u32 a;
    /* A 3D texture is filtered isotropically, the application's value
     * kept and answered: no scene has measured the card's anisotropic
     * footprint of a THREE_D texture (the tex3d scenes run at no forced
     * level), and the extension's degree is the implementation's choice */
    if (t->target == GL_TEXTURE_3D) return 1;
    if (t->min_filter != GL_LINEAR && t->min_filter != GL_LINEAR_MIPMAP_NEAREST &&
        t->min_filter != GL_LINEAR_MIPMAP_LINEAR)
        return 1;
    a = t->max_aniso >= (GLfloat)GL_ANISO_MAX ? GL_ANISO_MAX : t->max_aniso >= 1.0f ? (u32)t->max_aniso : 1;
    if (gl_scr.aniso_force >= 2 && a < gl_scr.aniso_force) a = gl_scr.aniso_force;
    return a;
}

/* GL 1.4 3.8.14: does t compare, a depth texture (its chain's storage,
 * which a complete texture's base level has) under
 * GL_COMPARE_R_TO_TEXTURE. The TSC's compare (tsc_of) and the unit's
 * unit_shadow (gl_tex_validate, the key's ff_tss.shadow) both follow it, so
 * a lookup carries a reference exactly where the sampler compares (one
 * without the other is undefined: pushbuf/g3d_tex.h) */
static int compares(const struct gl_texobj *t)
{
    return t->chain_hw == GL_TH_Z32F && t->compare_mode == GL_COMPARE_R_TO_TEXTURE;
}

/* the sampler of t's parameters with the bias of the unit that samples
 * it (`bias`) as an entry of the TSC cache */
static u32 tsc_of(struct gl_texobj *t, GLfloat bias)
{
    struct g3d_sampler s;
    u32 k[8], i, *w;
    /* GL 1.4 3.8.8: the object's bias (GL_TEXTURE_LOD_BIAS, 0 below 1.4)
     * plus the unit's (GL_EXT_texture_lod_bias), the sum clamped to
     * [-GL_MAX_TEXTURE_LOD_BIAS, GL_MAX_TEXTURE_LOD_BIAS] (not a number:
     * none); g3d_tsc_entry's [-16, 15] then holds it. Mesa's state tracker
     * sums the two the same way (st_atom_sampler.c st_convert_sampler) */
    bias = t->lod_bias + bias;
    if (!(bias == bias)) bias = 0.0f;
    bias = bias < -GL_LOD_BIAS_MAX ? -GL_LOD_BIAS_MAX : bias > GL_LOD_BIAS_MAX ? GL_LOD_BIAS_MAX : bias;
    if (t->tsc_gen == gl_scr.tsc_gen && t->tsc_pver == t->pver && t->tsc_force == gl_scr.aniso_force &&
        t->tsc_bias == gl_fui(bias) && gl_scr.tsc_gen)
        return t->tsc;
    memset(&s, 0, sizeof s);
    s.wrap_u = wrap_hw(t->wrap_s);
    /* a 1D texture is one row: t clamped to it (GL_TEXTURE_WRAP_T kept, not used) */
    s.wrap_v = t->target == GL_TEXTURE_1D ? G3D_WRAP_EDGE : wrap_hw(t->wrap_t);
    s.wrap_p = t->target == GL_TEXTURE_3D ? wrap_hw(t->wrap_r) : G3D_WRAP_REPEAT;     /* r: a 3D texture's only */
    /* a cube map's faces filter each within itself (docs/hw/3d.md "Cube
     * maps"): s and t to the face's edge (GL_REPEAT and GL_CLAMP too, as
     * G3D_SAMPLER_CUBE makes them for the HAL; GL_MIRRORED_REPEAT is the
     * edge exactly, the face's s and t never leaving [0, 1], 3.8.6),
     * GL_CLAMP_TO_BORDER to the
     * border (1.3 3.8.6: the face's s and t through 3.8.7's wraps; the card
     * takes BORDER per face, tex13/border-cube); r unused */
    if (t->target == GL_TEXTURE_CUBE_MAP_ARB) {
        s.wrap_u = t->wrap_s == GL_CLAMP_TO_BORDER ? G3D_WRAP_BORDER : G3D_WRAP_EDGE;
        s.wrap_v = t->wrap_t == GL_CLAMP_TO_BORDER ? G3D_WRAP_BORDER : G3D_WRAP_EDGE;
        s.wrap_p = G3D_WRAP_EDGE;
    }
    s.mag = t->mag_filter == GL_NEAREST ? G3D_FILTER_NEAREST : G3D_FILTER_LINEAR;
    s.min = t->min_filter == GL_NEAREST || t->min_filter == GL_NEAREST_MIPMAP_NEAREST ||
            t->min_filter == GL_NEAREST_MIPMAP_LINEAR ? G3D_FILTER_NEAREST : G3D_FILTER_LINEAR;
    s.mip = !mipmapped(t->min_filter) ? G3D_MIP_NONE
          : t->min_filter == GL_NEAREST_MIPMAP_NEAREST || t->min_filter == GL_LINEAR_MIPMAP_NEAREST ? G3D_MIP_NEAREST
          : G3D_MIP_LINEAR;
    s.max_aniso = aniso_of(t);
    /* GL_SGIS_texture_lod's clamp of the level of detail (GL 1.1: none;
     * the TIC's levels bound it). The TSC's range is 0 .. 15 */
    s.min_lod = t->min_lod > 0.0f ? t->min_lod : 0.0f;
    s.max_lod = t->max_lod < 15.0f ? t->max_lod : 15.0f;
    if (s.max_lod < s.min_lod) s.max_lod = s.min_lod;
    s.lod_bias = bias;
    /* an index texture's border by its table's base format (pal.c pal_base, G6) */
    border_hw((u32)t->base_level < GL_TEX_LEVELS && t->img[t->base_level].base == GL_BASE_INDEX ? th_of(t->pal_base)
                                                                                                 : t->chain_hw,
              t->border, s.border);
    /* GL 1.4's depth compare (3.8.14): the sampler's, GL_LEQUAL or GL_GEQUAL
     * (D8, D10; under LINEAR each of the four texels compared and the 0s
     * and 1s weighed, 3.8.14's "more than one depth texture value":
     * docs/hw/3d.md "Depth compare"); none on any other texture */
    s.compare = compares(t) ? (u32)t->compare_func : 0u;
    g3d_tsc_entry(k, &s);
    if (!gl_scr.tsc_gen) gl_scr.tsc_gen = 1;
    for (i = 0; i < gl_scr.ntsc; i++)
        if (!memcmp(gl_scr.tsc_tab[i], k, sizeof k)) break;
    if (i == gl_scr.ntsc) {
        u32 u;
        if (gl_scr.ntsc == GL_TSC_N) {  /* full: start again once nothing queued uses an entry */
            gl_idle();
            gl_scr.ntsc = 0;
            gl_scr.tsc_gen++;
            for (u = 0; u < GL_TEX_UNITS; u++) gl_scr.bound_tsc[u] = -1;
        }
        i = gl_scr.ntsc++;
        memcpy(gl_scr.tsc_tab[i], k, sizeof k);
        w = (u32 *)((u8 *)gl_scr.txc.cpu + G3D_TSC_OFF + i * 32);
        memcpy(w, k, sizeof k);
        (void)*(volatile u32 *)&w[7];
        gl_scr.tex_flush = 1;
    }
    t->tsc = i;
    t->tsc_gen = gl_scr.tsc_gen;
    t->tsc_pver = t->pver;
    t->tsc_force = gl_scr.aniso_force;
    t->tsc_bias = gl_fui(bias);
    return i;
}

/* the TIC entry of t is read by the batch being written */
static void tic_mark(struct gl_texobj *t)
{
    struct gl_tic_slot *s = &gl_scr.tic[t->tic];
    if (s->batch != gl_scr.batch) {
        s->batch = gl_scr.batch;
        gl_scr.tic_used[gl_scr.ntic_used++] = (u16)t->tic;
    }
    t->batch = gl_scr.batch;
}

void gl_tex_touch(struct gl_context *c)
{
    u32 u;
    for (u = 0; u < GL_TEX_UNITS; u++)
        if (c->unit_on[u] && c->unit_obj[u] && c->unit_obj[u]->tic >= 0) tic_mark(c->unit_obj[u]);
}

/* the driver's forced anisotropy, asked once a batch (gl_os.aniso) */
static void aniso_force(void)
{
    u32 f;
    if (!gl_scr.os.aniso || gl_scr.aniso_batch == gl_scr.batch) return;
    gl_scr.aniso_batch = gl_scr.batch;
    f = gl_scr.os.aniso(gl_scr.os.ctx);
    f = f >= 16 ? 16 : f >= 8 ? 8 : f >= 4 ? 4 : f >= 2 ? 2 : 0;
    if (f != gl_scr.aniso_force) {
        gl_log("anisotropic filtering: %u forced on linear minification by the driver's settings (0: the application's)", f);
        gl_scr.aniso_force = f;         /* every texture's TSC entry is made again at its next use (tsc_of) */
    }
}

int gl_tex_validate(struct gl_context *c)
{
    struct gl_texobj *use[GL_TEX_UNITS];
    u32 u, any, tsc[GL_TEX_UNITS], round;
    aniso_force();
    /* an entry is marked as the batch's when taken, so the next unit's take
     * passes it by; a take that had to wait for the GPU (a kick: a new
     * batch) may still take one an earlier unit got: then once more */
    for (round = 0;; round++) {
        int lost_one = 0;
        any = 0;
        for (u = 0; u < GL_TEX_UNITS; u++) {
            /* the enables go cube map (GL_ARB_texture_cube_map), 3D (GL
             * 1.2), 2D, 1D (1.3 3.8.15): the first that is on wins; an
             * incomplete texture of the target that wins is the unit off */
            u8 cube = (u8)gl_unit_on(c, u, GLC_TEXTURE_CUBE_MAP);
            u8 d3 = (u8)(!cube && gl_unit_on(c, u, GLC_TEXTURE_3D));
            int tex2d = gl_unit_on(c, u, GLC_TEXTURE_2D);
            struct gl_texobj *t = cube ? c->bound_cube[u] : d3 ? c->bound_3d[u] : tex2d ? c->bound[u] : c->bound_1d[u];
            u8 on = (u8)((cube || d3 || tex2d || gl_unit_on(c, u, GLC_TEXTURE_1D)) && gl_tex_complete(t));
            u8 base = on ? t->img[t->base_level].base : 0, shadow = (u8)(on && compares(t));
            if (!on) cube = d3 = 0;
            /* an index texture: its levels converted with the table in force
             * (pal.c), sampled as a texture of that table's base format (G6) */
            if (base == GL_BASE_INDEX) {
                if (gl_pal_validate(c, t)) return 0;
                base = gl_pal_of(c, t)->base;
            }
            /* a depth texture is a texture of its GL_DEPTH_TEXTURE_MODE's
             * base format to the environment (GL 1.4 3.8.5, 3.8.13), the
             * compare's result or the depth alike (3.8.14) */
            if (base == GL_BASE_DEPTH)
                base = t->depth_mode == GL_INTENSITY ? GL_BASE_INTENSITY : t->depth_mode == GL_ALPHA ? GL_BASE_ALPHA
                     : GL_BASE_LUMINANCE;
            if (on != c->unit_on[u] || base != c->unit_base[u] || cube != c->unit_cube[u] || d3 != c->unit_3d[u] ||
                shadow != c->unit_shadow[u]) {
                c->unit_on[u] = on;
                c->unit_base[u] = base;
                c->unit_cube[u] = cube;
                c->unit_3d[u] = d3;
                c->unit_shadow[u] = shadow;
                c->dirty |= GL_D_PROG;
            }
            use[u] = on ? t : NULL;
            c->unit_obj[u] = use[u];
            if (!on) continue;
            if (t->tic < 0) {
                if ((t->tic = tic_take(t)) < 0) return 0;
                tic_write((u32)t->tic, t);
            }
            tic_mark(t);
            tsc[u] = tsc_of(t, c->lod_bias[u]);
            any = 1;
        }
        for (u = 0; u < GL_TEX_UNITS; u++)
            if (use[u] && use[u]->tic < 0) lost_one = 1;
        if (!lost_one) break;
        if (round == 3) return 0;
    }
    if (!any) return !gl_scr.lost;
    if (gl_scr.tex_flush) {
        g3d_tex_flush(gl_scr.pb);
        gl_scr.tex_flush = 0;
    }
    for (u = 0; u < GL_TEX_UNITS; u++) {
        struct gl_texobj *t = use[u];
        if (!t) continue;
        if (gl_scr.bound_tic[u] != t->tic || gl_scr.bound_tsc[u] != (s32)tsc[u]) {
            g3d_tex_bind(gl_scr.pb, 2, u, (u32)t->tic, tsc[u]);
            gl_scr.bound_tic[u] = t->tic;
            gl_scr.bound_tsc[u] = (s32)tsc[u];
        }
        tic_mark(t);                    /* tsc_of may have waited: a new batch */
    }
    return !gl_scr.lost;
}

int gl_tex_unit_compares(const struct gl_context *c, u32 u)
{
    const struct gl_texobj *t;
    const struct gl_tex_image *b;
    /* the target the enables name, as gl_tex_validate takes it: a cube map
     * or a 3D texture never has a depth base level (3.8.1) */
    if (gl_unit_on(c, u, GLC_TEXTURE_CUBE_MAP) || gl_unit_on(c, u, GLC_TEXTURE_3D)) return 0;
    if (gl_unit_on(c, u, GLC_TEXTURE_2D)) t = c->bound[u];
    else if (gl_unit_on(c, u, GLC_TEXTURE_1D)) t = c->bound_1d[u];
    else return 0;
    if (!t || t->compare_mode != GL_COMPARE_R_TO_TEXTURE || (u32)t->base_level >= GL_TEX_LEVELS) return 0;
    b = &t->img[t->base_level];
    return b->w && b->base == GL_BASE_DEPTH;
}

/* GL_ARB_multitexture: the unit the texture state calls act on, below
 * GL_MAX_TEXTURE_UNITS (gl_units) */
void gli_ActiveTextureARB(struct gl_context *c, GLenum texture)
{
    GL_OUTSIDE(c);
    if (texture < GL_TEXTURE0_ARB || texture >= GL_TEXTURE0_ARB + gl_units()) {
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
    c->active_unit = texture - GL_TEXTURE0_ARB;
}

/* ------------------------------------------------------------ priorities, residency (WP4) */

/* 3.8.11: the priorities are kept (GL_TEXTURE_PRIORITY); a name that is
 * not a texture's, and 0, are ignored */
void gli_PrioritizeTextures(struct gl_context *c, GLsizei n, const GLuint *textures, const GLclampf *priorities)
{
    GLsizei i;
    GL_OUTSIDE(c);
    if (n < 0) {
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    if (!textures || !priorities) return;
    for (i = 0; i < n; i++) {
        struct gl_texobj *t;
        if (textures[i] && (t = lookup(c->ns, textures[i])) != NULL && t->target)
            t->priority = gl_clampf(priorities[i]);
    }
}

/* 3.8.11, 6.1.3: every texture stays in VRAM, so every texture is
 * resident: GL_TRUE and residences untouched; a name that is 0 or not a
 * texture's is GL_INVALID_VALUE */
GLboolean gli_AreTexturesResident(struct gl_context *c, GLsizei n, const GLuint *textures, GLboolean *residences)
{
    GLsizei i;
    (void)residences;
    if (c->in_begin) {
        gl_error(c, GL_INVALID_OPERATION);
        return GL_FALSE;
    }
    if (n < 0) {
        gl_error(c, GL_INVALID_VALUE);
        return GL_FALSE;
    }
    for (i = 0; i < n && textures; i++) {
        struct gl_texobj *t;
        if (!textures[i] || !(t = lookup(c->ns, textures[i])) || !t->target) {
            gl_error(c, GL_INVALID_VALUE);
            return GL_FALSE;
        }
    }
    return GL_TRUE;
}
