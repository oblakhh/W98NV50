/* SPDX-License-Identifier: MIT */
/*
 * pal.c - 8-bit paletted textures: GL_EXT_paletted_texture and
 * GL_EXT_shared_texture_palette (docs/history/plans/paletted.md 3.3, the points
 * G1-G12 of its results; gl/design.md 5 "Paletted textures").
 *
 * Tables. Every texture object has a colour table (its `pal`, NULL while
 * it is the initial one: one RGBA entry (1, 1, 1, 1), gl_pal_init), each
 * proxy target one without entries, and the context the shared one
 * (GL_SHARED_TEXTURE_PALETTE_EXT). glColorTableEXT sets a table from
 * `width` pixels of client data, unpacked under the unpack state with
 * the transfer operations as a 1D texture's (P "Palette Specification
 * Commands"), kept as R, G, B, A bytes with the base format of its
 * internal format, at most GL_PAL_MAX entries (G2). Every change gives
 * the table a new stamp (gl_screen.pal_stamp).
 *
 * Images. A colour index internal format (GL_COLOR_INDEX1..16_EXT) is
 * the base GL_BASE_INDEX: its level keeps the indices in process memory,
 * one byte a texel whatever the format (G2), unpacked from GL_COLOR_INDEX
 * data with the index shift, offset and I_TO_I map (G5), and its place in
 * the object's chain (GL_TH_RGBA8) holds them converted: each texel the
 * table's entry, as the table's base format makes a texel of it (table
 * 3.15: luminance (L, L, L, 1), alpha (0, 0, 0, A), intensity (I, I, I,
 * I), luminance-alpha (L, L, L, A), RGB (R, G, B, 1)). One storage for
 * every table, so a table of another base needs no new chain.
 *
 * Which table and when. The table in force is the shared one while its
 * enable is on, else the texture's own (S: "all lookups that would
 * normally be done on the texture's palette", G10); its base format is
 * the texture's to the environment (G6; tex.c gl_tex_validate). A chain
 * converted with a table carries that table's stamp (pal_conv). At a
 * draw, gl_tex_validate asks gl_pal_validate for every unit that samples
 * an index texture: a stamp that differs converts every level in the
 * chain again (pushbuf/g3d_pal.c, rows into the vertex ring, the 2D
 * engine's copy: gl_tex_put_rows). A table that changes while nothing
 * samples a texture costs nothing, and a shared table changed every frame
 * converts the textures drawn after the change, each once. An image or
 * sub-image converts its rectangle at once when the chain is current
 * with the table in force, else it leaves the chain stale (pal_conv 0)
 * for the next draw.
 */
#include "tex_int.h"
#include "g3d_pal.h"
#include "g3d_tex.h"

const struct gl_pal gl_pal_init = { GL_RGBA, 1, GL_BASE_RGBA, 1, { 255, 255, 255, 255 } };

static u32 stamp_new(void)
{
    if (gl_scr.pal_stamp < 1) gl_scr.pal_stamp = 1;
    return ++gl_scr.pal_stamp;
}

/* ------------------------------------------------------------ the tables */

/* at every draw of an index texture: no caps lookup (the enable is on
 * only while the shared row is in force, state.c gl_cap_index) */
const struct gl_pal *gl_pal_of(const struct gl_context *c, const struct gl_texobj *t)
{
    if (gl_on(c, GLC_SHARED_TEXTURE_PALETTE)) return c->shpal ? c->shpal : &gl_pal_init;
    return t->pal ? t->pal : &gl_pal_init;
}

/* entry i as a texel of the table's base format (table 3.15) */
static void texel_of(const struct gl_pal *p, u32 i, u8 *o)
{
    const u8 *e = p->rgba + i * 4u;
    switch (p->base) {
    case GL_BASE_ALPHA: o[0] = o[1] = o[2] = 0; o[3] = e[3]; break;
    case GL_BASE_LUMINANCE: o[0] = o[1] = o[2] = e[0]; o[3] = 255; break;
    case GL_BASE_LUMINANCE_ALPHA: o[0] = o[1] = o[2] = e[0]; o[3] = e[3]; break;
    case GL_BASE_INTENSITY: o[0] = o[1] = o[2] = o[3] = e[0]; break;
    case GL_BASE_RGB: o[0] = e[0]; o[1] = e[1]; o[2] = e[2]; o[3] = 255; break;
    default: o[0] = e[0]; o[1] = e[1]; o[2] = e[2]; o[3] = e[3]; break;
    }
}

/* entry i as glGetColorTableEXT and glGetTexImage give it: the base's
 * components among R, G, B and A by table 6.1, the others 0 and alpha 1;
 * a luminance format then takes R alone (teximage.c get_pack) */
void gl_pal_get_rgba(const struct gl_pal *p, u32 i, u8 *o)
{
    const u8 *e = p->rgba + i * 4u;
    o[0] = o[1] = o[2] = 0;
    o[3] = 255;
    switch (p->base) {
    case GL_BASE_ALPHA: o[3] = e[3]; break;
    case GL_BASE_LUMINANCE: case GL_BASE_INTENSITY: o[0] = e[0]; break;
    case GL_BASE_LUMINANCE_ALPHA: o[0] = e[0]; o[3] = e[3]; break;
    case GL_BASE_RGB: o[0] = e[0]; o[1] = e[1]; o[2] = e[2]; break;
    default: o[0] = e[0]; o[1] = e[1]; o[2] = e[2]; o[3] = e[3]; break;
    }
}

/* the converter's 256 words (G3D_TF_RGBA8, gl/tex.c's GL_TH_RGBA8):
 * entry i & (width - 1) at index i (G3) */
static void words_of(const struct gl_pal *p, u32 *words)
{
    u8 t[GL_PAL_MAX * 4];
    u32 i, w = p->width ? p->width : 1u;
    for (i = 0; i < w; i++) texel_of(p, i, t + i * 4u);
    g3d_pal_table(words, G3D_TF_RGBA8, t, w);
}

/* the slot of the table `target` names (G1): a texture's, a proxy's
 * (*proxy set) or the shared one; NULL with GL_INVALID_ENUM */
static struct gl_pal **slot_of(struct gl_context *c, GLenum target, int proxies, int *proxy)
{
    u32 u = c->active_unit;
    *proxy = 0;
    switch (target) {
    case GL_TEXTURE_1D: return &c->bound_1d[u]->pal;
    case GL_TEXTURE_2D: return &c->bound[u]->pal;
    case GL_TEXTURE_3D:
        if (gl_has_tex3d()) return &c->bound_3d[u]->pal;
        break;
    case GL_TEXTURE_CUBE_MAP_ARB:
        if (gl_has_cube()) return &c->bound_cube[u]->pal;
        break;
    case GL_SHARED_TEXTURE_PALETTE_EXT:
        if (gl_has_shpal()) return &c->shpal;
        break;
    case GL_PROXY_TEXTURE_1D: case GL_PROXY_TEXTURE_2D: case GL_PROXY_TEXTURE_3D: case GL_PROXY_TEXTURE_CUBE_MAP_ARB:
        if (!proxies) break;
        if (target == GL_PROXY_TEXTURE_3D && !gl_has_tex3d()) break;
        if (target == GL_PROXY_TEXTURE_CUBE_MAP_ARB && !gl_has_cube()) break;
        *proxy = 1;
        return &c->proxy_pal[target == GL_PROXY_TEXTURE_1D ? 0 : target == GL_PROXY_TEXTURE_2D ? 1
                             : target == GL_PROXY_TEXTURE_3D ? 2 : 3];
    }
    gl_error(c, GL_INVALID_ENUM);
    return NULL;
}

/* the table in a slot, made from the initial one when it has none; NULL
 * with GL_OUT_OF_MEMORY */
static struct gl_pal *own(struct gl_context *c, struct gl_pal **slot)
{
    if (!*slot) {
        if (!(*slot = (struct gl_pal *)gl_alloc(sizeof **slot))) {
            gl_error(c, GL_OUT_OF_MEMORY);
            return NULL;
        }
        memcpy(*slot, &gl_pal_init, sizeof **slot);
    }
    return *slot;
}

/* a client format and type for a table (P: the formats and types of
 * glDrawPixels but GL_BITMAP; the colour formats are the ones a table
 * takes); 1, or 0 with the error */
static int table_format_ok(struct gl_context *c, GLenum format, GLenum type)
{
    switch (format) {
    case GL_RED: case GL_GREEN: case GL_BLUE: case GL_ALPHA: case GL_LUMINANCE: case GL_LUMINANCE_ALPHA: case GL_RGB:
    case GL_RGBA:
        break;
    case GL_BGR_EXT: case GL_BGRA_EXT:
        if (gl_has_bgra()) break;
        /* fall through */
    default:
        gl_error_enum(c, format, type);
        return 0;
    }
    if (type == GL_BITMAP || !gl_px_esize(type)) {
        gl_error_enum(c, format, type);
        return 0;
    }
    return gl_px_type_ok(c, format, type);
}

/* `n` entries from client data into p->rgba from entry `start` on: a row
 * of n pixels under the unpack state with the transfer operations */
static int unpack_entries(struct gl_context *c, struct gl_pal *p, u32 start, u32 n, GLenum format, GLenum type,
                          const GLvoid *data)
{
    u32 bit;
    const u8 *src;
    if (!data || !n) return 0;
    src = gl_px_row(&c->unpack, n, 1, format, type, data, 0, &bit);
    gl_px_unpack_rgba8(c, &c->unpack, format, type, src, bit, n, p->rgba + start * 4u, GL_PX_XFER);
    return 0;
}

static int pow2(GLsizei v)
{
    return v > 0 && (v & (v - 1)) == 0;
}

void gli_ColorTableEXT(struct gl_context *c, GLenum target, GLenum internalFormat, GLsizei width, GLenum format,
                       GLenum type, const GLvoid *table)
{
    struct gl_pal **slot, *p;
    int proxy;
    u32 base;
    GL_OUTSIDE(c);
    if (!(slot = slot_of(c, target, 1, &proxy))) return;
    base = gl_tex_base_of((GLint)internalFormat);
    if (base < GL_BASE_ALPHA || base > GL_BASE_RGBA) {     /* P: a table's format is a colour one, no index */
        gl_error_enum(c, internalFormat, 0);
        return;
    }
    if (width < 0 || !pow2(width)) {    /* P: a power of two, at least one */
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    if (!table_format_ok(c, format, type)) return;
    if (proxy) {                        /* resized and its parameters set, no data read (P) */
        if (!(p = own(c, slot))) return;
        p->internal = (GLint)internalFormat;
        p->base = (u8)base;
        p->width = (u32)width <= GL_PAL_MAX ? (u32)width : 0u;   /* one it could not take: width and sizes 0 */
        return;
    }
    if ((u32)width > GL_PAL_MAX) {      /* G2: the widest table kept */
        gl_error_why(c, GL_INVALID_VALUE, "a colour table of %d entries (at most %u)", width, GL_PAL_MAX);
        return;
    }
    if (!(p = own(c, slot))) return;
    p->internal = (GLint)internalFormat;
    p->base = (u8)base;
    p->width = (u32)width;
    memset(p->rgba, 0, sizeof p->rgba);
    unpack_entries(c, p, 0, (u32)width, format, type, table);
    p->stamp = stamp_new();
}

void gli_ColorSubTableEXT(struct gl_context *c, GLenum target, GLsizei start, GLsizei count, GLenum format,
                          GLenum type, const GLvoid *data)
{
    struct gl_pal **slot, *p;
    int proxy;
    u32 w;
    GL_OUTSIDE(c);
    if (!(slot = slot_of(c, target, 0, &proxy))) return;
    if (!table_format_ok(c, format, type)) return;
    w = *slot ? (*slot)->width : gl_pal_init.width;
    if (start < 0 || count < 0 || (u32)start > w) {   /* C, "Errors": a start beyond the table */
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    if ((u32)count > w - (u32)start) count = (GLsizei)(w - (u32)start);   /* P: the count clamped to the table */
    if (!count) return;
    if (!(p = own(c, slot))) return;
    unpack_entries(c, p, (u32)start, (u32)count, format, type, data);
    p->stamp = stamp_new();
}

void gli_GetColorTableEXT(struct gl_context *c, GLenum target, GLenum format, GLenum type, GLvoid *data)
{
    struct gl_pal **slot;
    const struct gl_pal *p;
    u8 rgba[GL_PAL_MAX * 4];
    u32 i, bit;
    u8 *dst;
    int proxy;
    GL_OUTSIDE(c);
    if (!(slot = slot_of(c, target, 0, &proxy))) return;
    if (!table_format_ok(c, format, type)) return;
    p = *slot ? *slot : &gl_pal_init;
    if (!data) return;
    for (i = 0; i < p->width; i++) {
        gl_pal_get_rgba(p, i, rgba + i * 4u);
        if (format == GL_LUMINANCE || format == GL_LUMINANCE_ALPHA) rgba[i * 4u + 1] = rgba[i * 4u + 2] = 0;
    }
    dst = (u8 *)gl_px_row(&c->pack, p->width, 1, format, type, data, 0, &bit);
    gl_px_pack_rgba8(c, &c->pack, format, type, rgba, p->width, dst, 0);   /* no transfer (G8) */
}

/* GL_COLOR_TABLE_FORMAT_EXT .. _INTENSITY_SIZE_EXT (G8): 1 and *v, or 0
 * with the error */
static int table_param(struct gl_context *c, GLenum target, GLenum pname, GLint *v)
{
    struct gl_pal **slot;
    const struct gl_pal *p;
    int proxy, r = 0, g = 0, b = 0, a = 0, l = 0, in = 0;
    if (c->in_begin) {
        gl_error(c, GL_INVALID_OPERATION);
        return 0;
    }
    if (!(slot = slot_of(c, target, 1, &proxy))) return 0;
    p = *slot ? *slot : &gl_pal_init;
    switch (p->base) {
    case GL_BASE_ALPHA: a = 1; break;
    case GL_BASE_LUMINANCE: l = 1; break;
    case GL_BASE_LUMINANCE_ALPHA: l = a = 1; break;
    case GL_BASE_INTENSITY: in = 1; break;
    case GL_BASE_RGB: r = g = b = 1; break;
    default: r = g = b = a = 1; break;
    }
    if (!p->width) r = g = b = a = l = in = 0;     /* a proxy that could not be (P) */
    switch (pname) {
    case GL_COLOR_TABLE_FORMAT: *v = p->internal; return 1;
    case GL_COLOR_TABLE_WIDTH: *v = (GLint)p->width; return 1;
    case GL_COLOR_TABLE_RED_SIZE: *v = r ? 8 : 0; return 1;
    case GL_COLOR_TABLE_GREEN_SIZE: *v = g ? 8 : 0; return 1;
    case GL_COLOR_TABLE_BLUE_SIZE: *v = b ? 8 : 0; return 1;
    case GL_COLOR_TABLE_ALPHA_SIZE: *v = a ? 8 : 0; return 1;
    case GL_COLOR_TABLE_LUMINANCE_SIZE: *v = l ? 8 : 0; return 1;
    case GL_COLOR_TABLE_INTENSITY_SIZE: *v = in ? 8 : 0; return 1;
    }
    gl_error_enum(c, pname, 0);
    return 0;
}

void gli_GetColorTableParameterivEXT(struct gl_context *c, GLenum target, GLenum pname, GLint *params)
{
    GLint v;
    if (table_param(c, target, pname, &v) && params) *params = v;
}

void gli_GetColorTableParameterfvEXT(struct gl_context *c, GLenum target, GLenum pname, GLfloat *params)
{
    GLint v;
    if (table_param(c, target, pname, &v) && params) *params = (GLfloat)v;
}

/* ------------------------------------------------------------ images */

int gl_pal_is_index(GLint internal)
{
    return internal >= GL_COLOR_INDEX1_EXT && internal <= GL_COLOR_INDEX16_EXT;
}

/* P "Paletted Texture Formats": the integer types alone (G4) */
static int index_type_ok(GLenum type)
{
    switch (type) {
    case GL_BYTE: case GL_UNSIGNED_BYTE: case GL_SHORT: case GL_UNSIGNED_SHORT: case GL_INT: case GL_UNSIGNED_INT:
        return 1;
    }
    return 0;
}

int gl_pal_data_ok(struct gl_context *c, GLenum format, GLenum type)
{
    if (format != GL_COLOR_INDEX) {
        gl_error_why(c, GL_INVALID_OPERATION, "format %x for a colour index level (GL_COLOR_INDEX only)", format);
        return 0;
    }
    if (!index_type_ok(type)) {
        gl_error_enum(c, format, type);
        return 0;
    }
    return 1;
}

void gl_pal_image_free(struct gl_tex_image *im)
{
    gl_free(im->idx);
    im->idx = NULL;
}

void gl_pal_obj_free(struct gl_texobj *t)
{
    u32 f, l, nf = t->target == GL_TEXTURE_CUBE_MAP_ARB ? 6u : 1u;
    for (f = 0; f < nf; f++)
        for (l = 0; l < GL_TEX_LEVELS; l++) gl_pal_image_free(gl_tex_image_of(t, f, l));
    gl_free(t->pal);
    t->pal = NULL;
}

void gl_pal_context_fini(struct gl_context *c)
{
    u32 i;
    for (i = 0; i < 4; i++) {
        gl_free(c->proxy_pal[i]);
        c->proxy_pal[i] = NULL;
    }
    gl_free(c->shpal);
    c->shpal = NULL;
}

/* the rows of a colour index rectangle converted through words */
struct conv_rows {
    const struct gl_tex_image *im;
    u32 x, y, z, w;
    const u32 *words;
};

static void conv_row(void *ctx, u32 r, u8 *dst)
{
    const struct conv_rows *k = (const struct conv_rows *)ctx;
    const u8 *s = k->im->idx + ((size_t)k->z * k->im->h + k->y + r) * k->im->w + k->x;
    g3d_pal_row((u32 *)(void *)dst, s, k->w, k->words);
}

/* columns x .. x + w - 1, rows y .. y + h - 1, slices z .. z + d - 1 of
 * level l of face fc into the chain; 0, or 1 (no ring space) */
static int convert(struct gl_context *c, struct gl_texobj *t, u32 fc, u32 l, u32 x, u32 y, u32 z, u32 w, u32 h,
                   u32 d, const u32 *words)
{
    struct conv_rows k;
    u32 i, n;
    k.im = gl_tex_image_of(t, fc, l);
    k.x = x;
    k.y = y;
    k.w = w;
    k.words = words;
    for (i = 0; i < d; i++) {
        k.z = z + i;
        if (gl_tex_put_rows(t, fc, l, z + i, x, y, w, h, conv_row, &k)) return 1;
    }
    n = w * h * d;
    c->stat.pal_t += n & 1023u;
    c->stat.pal_kt += (n >> 10) + (c->stat.pal_t >> 10);
    c->stat.pal_t &= 1023u;
    return 0;
}

int gl_pal_validate(struct gl_context *c, struct gl_texobj *t)
{
    const struct gl_pal *p = gl_pal_of(c, t);
    u32 words[G3D_PAL_N], f, l, nf = t->target == GL_TEXTURE_CUBE_MAP_ARB ? 6u : 1u;
    if (t->pal_conv == p->stamp) return 0;
    words_of(p, words);
    for (f = 0; f < nf; f++)
        for (l = 0; l < GL_TEX_LEVELS; l++) {
            const struct gl_tex_image *im = gl_tex_image_of(t, f, l);
            if (!im->w || !im->in_bo || !im->idx) continue;
            if (convert(c, t, f, l, 0, 0, 0, im->w, im->h, t->target == GL_TEXTURE_3D ? im->d : 1u, words)) return 1;
        }
    c->stat.pal_conv++;
    t->pal_conv = p->stamp;
    if (t->pal_base != p->base) {       /* the border colour follows the table's base (tex.c tsc_of) */
        t->pal_base = p->base;
        t->pver++;
    }
    return 0;
}

int gl_pal_store(struct gl_context *c, struct gl_texobj *t, u32 fc, u32 l, u32 x, u32 y, u32 z, u32 w, u32 h, u32 d,
                 GLenum type, const GLvoid *pixels, u32 iw, u32 ih, u32 sx, u32 sy, u32 sz, u32 three)
{
    struct gl_tex_image *im = gl_tex_image_of(t, fc, l);
    struct gl_pixelstore ps = c->unpack;
    const struct gl_pal *p;
    GLuint *v;
    u32 i, r, j, bit;
    if (!im->idx || !w || !h || !d) return 0;
    if (pixels) {
        /* the groups skipped keep the rows' length, the rows the images' height (tex.c client_init) */
        ps.skip_pixels += (GLint)sx;
        ps.skip_rows += (GLint)sy;
        if (!ps.row_length) ps.row_length = (GLint)iw;
        if (three) {
            ps.skip_images += (GLint)sz;
            if (ps.image_height <= 0) ps.image_height = (GLint)ih;
        }
        if (!(v = (GLuint *)gl_alloc(w * sizeof *v))) {
            gl_error(c, GL_OUT_OF_MEMORY);
            return 1;
        }
        for (i = 0; i < d; i++)
            for (r = 0; r < h; r++) {
                const u8 *src = three ? gl_px_row3(&ps, iw, ih, GL_COLOR_INDEX, type, pixels, i, r, &bit)
                                      : gl_px_row(&ps, iw, ih, GL_COLOR_INDEX, type, pixels, r, &bit);
                u8 *dst = im->idx + ((size_t)(z + i) * im->h + y + r) * im->w + x;
                /* shift, offset, I_TO_I under GL_MAP_COLOR (G5); the low 8 bits kept */
                gl_px_unpack_index(c, &ps, type, src, bit, w, v, GL_PX_XFER);
                for (j = 0; j < w; j++) dst[j] = (u8)v[j];
            }
        gl_free(v);
    }
    /* the chain current with the table in force takes the rectangle now,
     * else it is converted whole at its next draw */
    p = gl_pal_of(c, t);
    if (t->pal_conv == p->stamp && im->in_bo) {
        u32 words[G3D_PAL_N];
        words_of(p, words);
        if (convert(c, t, fc, l, x, y, z, w, h, d, words)) t->pal_conv = 0;
    } else {
        t->pal_conv = 0;
    }
    return 0;
}

int gl_pal_level(struct gl_context *c, struct gl_texobj *t, struct gl_tex_image *im, u32 level)
{
    u32 n = im->w * im->h * (im->d ? im->d : 1u);
    gl_pal_image_free(im);
    if (!(im->idx = (u8 *)gl_alloc(n))) {
        gl_error(c, GL_OUT_OF_MEMORY);
        return 1;
    }
    /* G12: no levels made below an index image (genmip.c gl_tex_genmip_on) */
    if (t->gen_mipmap && (GLint)level == t->base_level && !(c->logged & GL_LOG_PALMIP)) {
        c->logged |= GL_LOG_PALMIP;
        gl_log("texture %u: GL_GENERATE_MIPMAP on a colour index image: no levels generated (each context logs this "
               "once)", t->name);
    }
    return 0;
}

int gl_pal_get_rows(struct gl_context *c, struct gl_texobj *t, const struct gl_tex_image *im, GLenum format,
                    GLenum type, GLvoid *pixels, u32 three)
{
    const struct gl_pal *p = gl_pal_of(c, t);
    u32 nz = three ? im->d : 1u, z, r, j, bit;
    u8 *rgba;
    GLuint *v;
    if (!im->idx) return 0;
    if (!(rgba = (u8 *)gl_alloc(im->w * (4u + sizeof *v)))) {
        gl_error(c, GL_OUT_OF_MEMORY);
        return 1;
    }
    v = (GLuint *)(void *)(rgba + im->w * 4u);
    for (z = 0; z < nz; z++)
        for (r = 0; r < im->h; r++) {
            const u8 *s = im->idx + ((size_t)z * im->h + r) * im->w;
            u8 *dst = three ? (u8 *)gl_px_row3(&c->pack, im->w, im->h, format, type, pixels, z, r, &bit)
                            : (u8 *)gl_px_row(&c->pack, im->w, im->h, format, type, pixels, r, &bit);
            if (format == GL_COLOR_INDEX) {             /* the indices (G7), no transfer */
                for (j = 0; j < im->w; j++) v[j] = s[j];
                gl_px_pack_index(c, &c->pack, type, v, im->w, dst, bit, 0);
                continue;
            }
            /* through the table in force, by table 6.1 (G7) */
            for (j = 0; j < im->w; j++) {
                gl_pal_get_rgba(p, s[j] & (p->width - 1u), rgba + j * 4u);
                if (format == GL_LUMINANCE || format == GL_LUMINANCE_ALPHA) rgba[j * 4u + 1] = rgba[j * 4u + 2] = 0;
            }
            gl_px_pack_rgba8(c, &c->pack, format, type, rgba, im->w, dst, 0);
        }
    gl_free(rgba);
    return 0;
}
