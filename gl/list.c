/* SPDX-License-Identifier: MIT */
/*
 * list.c - display lists (GL 1.1 5.4; docs/history/plans/gl11-plan.md WP1):
 * glNewList, glEndList, glCallList(s), glGenLists, glDeleteLists,
 * glIsList, glListBase, the list names shared by DrvShareLists, and
 * glGet's GL_LIST_* values.
 *
 * Compiling. OPENGL32.DLL copies the entry table when a context is made
 * current, so the table cannot be swapped for a compiling one. The
 * generated entry of every command that goes into lists (gl/gen/gl_list.in,
 * tools/gen/gldispatch.py) tests c->list.compiling and calls the command's
 * saver gl_ls_<Name>, which appends a node to the list being built and
 * says whether the entry is done (GL_COMPILE) or goes on to execute the
 * command (GL_COMPILE_AND_EXECUTE). Only the canonical forms are saved:
 * the derived entries (glVertex3d, glColor3ub, ...) convert first. The
 * savers of commands whose arguments are scalars or arrays of a known
 * count are generated (gl/gen/gl_list.c); those below are written by
 * hand: images (copied with the unpack state of the moment into a packed
 * image, replayed under a packed unpack state), evaluator control points,
 * pixel maps, the names of glCallLists, and the array draws, which
 * compile to the glBegin, per element the enabled arrays' values, glEnd
 * that 2.8 defines them as. The commands 5.4 excepts (`now` in
 * gl_list.in) are never compiled: they run at once.
 *
 * Encoding. A list is a chain of chunks of 32-bit words (up to 64 KiB
 * each; one node larger than that gets a chunk of its own). A node is one
 * word (the opcode in the low half, the count of argument words in the
 * high half; 0xffff there: the count is the next word) and its argument
 * words; a node never spans chunks. Nodes hold no pointers.
 *
 * Replay calls gli_<Name> with the node's values, so a list behaves as
 * the same calls made again (state is read at execution, textures are
 * bound by name, errors are raised by the commands as they run).
 *
 * Names. A namespace (struct gl_listns) is a hash of names; contexts
 * share one after DrvShareLists (gl_list_share) as they share texture
 * names. A name glGenLists gave is a list that is empty (glIsList says
 * GL_TRUE). A list's body is reference-counted: its name holds one
 * reference, every run of it another.
 *
 * Memory. A list that cannot be stored (no memory, or a node beyond
 * GL_LIST_NODE_WORDS) is dropped at glEndList with GL_OUT_OF_MEMORY and
 * the name keeps what it had; a namespace holds at most GL_LIST_NAMES
 * names.
 */
#include "gl_int.h"
#include "gen/gl_list.h"
#include <stddef.h>

#define GL_LIST_HASH        256u            /* name buckets of a namespace */
#define GL_LIST_NAMES       0x100000u       /* most names of a namespace (glGenLists beyond: GL_OUT_OF_MEMORY) */
#define GL_LIST_CHUNK_MIN   64u             /* words of a list's first chunk; each further one four times the last */
#define GL_LIST_CHUNK_MAX   16380u          /* ... up to 64 KiB with the chunk's head */
#define GL_LIST_NODE_WORDS  0x4000000u      /* most argument words of one node (256 MiB) */

/* the opcodes beyond the commands' (gl/gen/gl_list.h) */
enum {
    LO_ERROR = GL_LO_COUNT,                 /* entry, error: a command whose arguments could not be saved raises
                                             * its error when the list runs */
    LO_DRAW_BEGIN,                          /* entry, mode: an array draw's glBegin; inside glBegin/glEnd it is
                                             * GL_INVALID_OPERATION and the nodes up to LO_DRAW_END are skipped */
    LO_DRAW_END
};

struct ls_chunk {
    struct ls_chunk *next;
    u32 used, cap;                          /* words */
    u32 w[1];
};

struct gl_listbody {
    u32 refs;
    struct ls_chunk *first;
};

struct gl_list {
    GLuint name;
    struct gl_list *next;                   /* its bucket's chain */
    struct gl_listbody *body;               /* NULL: empty (glGenLists' names, a list with no commands) */
};

struct gl_listns {
    u32 refs;                               /* contexts */
    u32 nlists;
    GLuint next_gen;                        /* where glGenLists looks first */
    struct gl_list *hash[GL_LIST_HASH];
};

struct gl_listbuild {
    struct gl_listbody *body;
    struct ls_chunk *last;
    u32 words;                              /* words of nodes so far */
    u8 oom;                                 /* a node could not be stored */
};

/* ------------------------------------------------------------ bodies */

static void body_unref(struct gl_listbody *b)
{
    struct ls_chunk *ch, *next;
    if (!b || --b->refs) return;
    for (ch = b->first; ch; ch = next) {
        next = ch->next;
        gl_free(ch);
    }
    gl_free(b);
}

/* a node of `words` argument words in the list being compiled (gl_list.h) */
u32 *gl_list_node(struct gl_context *c, u32 op, u32 words)
{
    struct gl_listbuild *b = c->list.build;
    struct ls_chunk *ch;
    u32 hdr = words >= 0xffffu ? 2u : 1u, need, *p;
    if (!b || b->oom) return NULL;
    if (words > GL_LIST_NODE_WORDS) {
        b->oom = 1;
        return NULL;
    }
    need = hdr + words;
    ch = b->last;
    if (!ch || ch->cap - ch->used < need) {
        u32 cap = ch ? ch->cap * 4u : GL_LIST_CHUNK_MIN;
        if (cap > GL_LIST_CHUNK_MAX) cap = GL_LIST_CHUNK_MAX;
        if (cap < need) cap = need;
        ch = (struct ls_chunk *)gl_alloc((u32)offsetof(struct ls_chunk, w) + cap * 4u);
        if (!ch) {
            b->oom = 1;
            return NULL;
        }
        ch->next = NULL;
        ch->used = 0;
        ch->cap = cap;
        if (b->last) b->last->next = ch;
        else b->body->first = ch;
        b->last = ch;
    }
    p = ch->w + ch->used;
    ch->used += need;
    b->words += need;
    if (hdr == 2u) {
        p[0] = op | 0xffff0000u;
        p[1] = words;
    } else {
        p[0] = op | (words << 16);
    }
    return p + hdr;
}

/* the command being compiled cannot be saved as given: it raises `err`
 * when the list runs (under GL_COMPILE_AND_EXECUTE the command itself
 * raises it now as well) */
static void ls_error(struct gl_context *c, GLenum err)
{
    u32 *p = gl_list_node(c, LO_ERROR, 2);
    if (p) {
        p[0] = gl_entry_cur;
        p[1] = err;
    }
}

/* ------------------------------------------------------------ names */

static struct gl_list **ns_slot(struct gl_listns *ns, GLuint name)
{
    struct gl_list **pp = &ns->hash[(name ^ (name >> 8)) % GL_LIST_HASH];
    while (*pp && (*pp)->name != name) pp = &(*pp)->next;
    return pp;
}

static struct gl_list *ns_find(struct gl_listns *ns, GLuint name)
{
    return name ? *ns_slot(ns, name) : NULL;
}

/* the list of a name, made (empty) if there is none; NULL: no memory, or
 * the namespace is full */
static struct gl_list *ns_make(struct gl_listns *ns, GLuint name)
{
    struct gl_list **pp = ns_slot(ns, name), *l = *pp;
    if (l) return l;
    if (ns->nlists >= GL_LIST_NAMES || !(l = (struct gl_list *)gl_alloc(sizeof *l))) return NULL;
    l->name = name;
    l->next = NULL;
    l->body = NULL;
    *pp = l;
    ns->nlists++;
    return l;
}

static void ns_remove(struct gl_listns *ns, struct gl_list **pp)
{
    struct gl_list *l = *pp;
    *pp = l->next;
    body_unref(l->body);
    gl_free(l);
    ns->nlists--;
}

static void ns_unref(struct gl_listns *ns)
{
    u32 i;
    if (!ns || --ns->refs) return;
    for (i = 0; i < GL_LIST_HASH; i++)
        while (ns->hash[i]) ns_remove(ns, &ns->hash[i]);
    gl_free(ns);
}

/* ------------------------------------------------------------ glNewList, glEndList */

static void build_drop(struct gl_context *c)
{
    if (c->list.build) {
        body_unref(c->list.build->body);
        gl_free(c->list.build);
    }
    c->list.build = NULL;
    c->list.compiling = 0;
    c->list.mode = 0;
    c->list.index = 0;
}

static void list_oom(struct gl_context *c, const char *what, GLuint list)
{
    if (!(c->logged & GL_LOG_LISTMEM)) {
        c->logged |= GL_LOG_LISTMEM;
        gl_log("%s: no memory for display list %u: GL_OUT_OF_MEMORY", what, list);
    }
    gl_error(c, GL_OUT_OF_MEMORY);
}

void gli_NewList(struct gl_context *c, GLuint list, GLenum mode)
{
    struct gl_listbuild *b;
    GL_OUTSIDE(c);
    if (!list) {
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    if (mode != GL_COMPILE && mode != GL_COMPILE_AND_EXECUTE) {
        gl_error_enum(c, mode, list);
        return;
    }
    if (c->list.compiling) {            /* no list inside a list */
        gl_error(c, GL_INVALID_OPERATION);
        return;
    }
    b = (struct gl_listbuild *)gl_alloc(sizeof *b);
    if (b) {
        memset(b, 0, sizeof *b);
        b->body = (struct gl_listbody *)gl_alloc(sizeof *b->body);
    }
    if (!b || !b->body) {
        gl_free(b);
        list_oom(c, "glNewList", list);
        return;
    }
    b->body->refs = 1;
    b->body->first = NULL;
    c->list.build = b;
    c->list.compiling = 1;
    c->list.mode = mode;
    c->list.index = list;
}

/* the list takes its name: until here the name has what it had (a list
 * may call its own old definition while it is compiled) */
void gli_EndList(struct gl_context *c)
{
    struct gl_listbuild *b = c->list.build;
    struct gl_list *l;
    GLuint name = c->list.index;
    GL_OUTSIDE(c);
    if (!c->list.compiling || !b) {
        gl_error(c, GL_INVALID_OPERATION);
        return;
    }
    if (b->oom || !(l = ns_make(c->list.ns, name))) {
        build_drop(c);
        list_oom(c, "glEndList", name);
        return;
    }
    body_unref(l->body);
    l->body = b->body;
    b->body = NULL;
    build_drop(c);
}

/* ------------------------------------------------------------ glGenLists, glDeleteLists, glIsList, glListBase */

/* `range` names in a row that are no lists, made empty lists (5.4) */
GLuint gli_GenLists(struct gl_context *c, GLsizei range)
{
    struct gl_listns *ns = c->list.ns;
    GLuint first, i, n = (GLuint)range;
    int wrapped = 0;
    if (c->in_begin) {
        gl_error(c, GL_INVALID_OPERATION);
        return 0;
    }
    if (range < 0) {
        gl_error(c, GL_INVALID_VALUE);
        return 0;
    }
    if (!range) return 0;
    if (n > GL_LIST_NAMES - ns->nlists) {
        list_oom(c, "glGenLists", n);
        return 0;
    }
    first = ns->next_gen ? ns->next_gen : 1;
    for (;;) {
        if (first + n - 1u < first) {   /* the range would pass the last name: once more from 1 */
            if (wrapped) return 0;
            wrapped = 1;
            first = 1;
        }
        for (i = 0; i < n && !ns_find(ns, first + i); i++) { }
        if (i == n) break;
        first += i + 1u;                /* past the name in the way */
        if (!first) first = 1;
    }
    for (i = 0; i < n; i++)
        if (!ns_make(ns, first + i)) {
            while (i-- > 0) ns_remove(ns, ns_slot(ns, first + i));
            list_oom(c, "glGenLists", n);
            return 0;
        }
    ns->next_gen = first + n;           /* 0 after the last name: from 1 again */
    return first;
}

/* names that are no lists are ignored (5.4) */
void gli_DeleteLists(struct gl_context *c, GLuint list, GLsizei range)
{
    struct gl_listns *ns = c->list.ns;
    GLuint i, n = (GLuint)range;
    GL_OUTSIDE(c);
    if (range < 0) {
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    if (n <= ns->nlists) {
        for (i = 0; i < n; i++) {
            struct gl_list **pp = ns_slot(ns, list + i);
            if (list + i && *pp) ns_remove(ns, pp);
        }
        return;
    }
    for (i = 0; i < GL_LIST_HASH; i++) {    /* more names than lists: by the lists */
        struct gl_list **pp = &ns->hash[i];
        while (*pp) {
            if ((*pp)->name - list < n) ns_remove(ns, pp);
            else pp = &(*pp)->next;
        }
    }
}

GLboolean gli_IsList(struct gl_context *c, GLuint list)
{
    if (c->in_begin) {
        gl_error(c, GL_INVALID_OPERATION);
        return GL_FALSE;
    }
    return ns_find(c->list.ns, list) ? GL_TRUE : GL_FALSE;
}

void gli_ListBase(struct gl_context *c, GLuint base)
{
    GL_OUTSIDE(c);
    c->list.base = base;
}

/* ------------------------------------------------------------ images */

/* The image commands (3.6.3): the image is taken out of client memory
 * when the command is compiled, with the unpack state of that moment
 * (row length, skips, alignment), into rows without gaps; the bytes
 * themselves are kept as given, so GL_UNPACK_SWAP_BYTES and
 * GL_UNPACK_LSB_FIRST are recorded with the image and set again for the
 * replay, whose unpack state is otherwise the packed one (alignment 1). A
 * 3D image (GL 1.2's glTexImage3D, glTexSubImage3D) is taken as its d
 * images one after the other, each by the image height and skip images of
 * that moment (1.2.1 3.8.1), and replayed with both 0. */

#define IMG_HAS   1u
#define IMG_SWAP  2u
#define IMG_LSB   4u
#define IMG_BYTES 0x10000000u               /* most bytes of an image in a list */

static u32 img_comps(GLenum format)
{
    switch (format) {
    case GL_COLOR_INDEX: case GL_STENCIL_INDEX: case GL_DEPTH_COMPONENT: case GL_RED: case GL_GREEN: case GL_BLUE:
    case GL_ALPHA: case GL_LUMINANCE:
        return 1;
    case GL_LUMINANCE_ALPHA: return 2;
    case GL_RGB: case GL_BGR_EXT: return 3;
    case GL_RGBA: case GL_BGRA_EXT: return 4;
    }
    return 0;
}

static u32 img_esize(GLenum type)
{
    switch (type) {
    case GL_UNSIGNED_BYTE: case GL_BYTE: return 1;
    case GL_UNSIGNED_SHORT: case GL_SHORT: return 2;
    case GL_UNSIGNED_INT: case GL_INT: case GL_FLOAT: return 4;
    }
    return 0;
}

/* a node of op with nscal scalar words (the caller's), then the image's
 * flags and its packed rows (of d images: a 3D image, `three`, else d is
 * 1); NULL: nothing to fill in (no memory, or the image cannot be taken
 * and the list has the command's error instead) */
static u32 *ls_image3(struct gl_context *c, u32 op, u32 nscal, GLsizei w, GLsizei h, GLsizei d, GLenum format,
                      GLenum type, const GLvoid *pixels, int three)
{
    const struct gl_pixelstore *ps = &c->unpack;
    const GLubyte *src = (const GLubyte *)pixels;
    u32 n = img_comps(format), s = img_esize(type), a, l, skip_px, skip_rows, flags, *p;
    u64 stride, row, total, img_rows, skip_img;
    GLubyte *dst;
    GLsizei r, k;
    if (!pixels) {                      /* no image (glTexImage's NULL, a glBitmap that only moves) */
        if (!(p = gl_list_node(c, op, nscal + 1u))) return NULL;
        p[nscal] = 0;
        return p;
    }
    if (w < 0 || h < 0 || d < 0) {
        ls_error(c, GL_INVALID_VALUE);
        return NULL;
    }
    if (gl_px_packed(type)) {           /* GL 1.2's packed types (3.6.4): a group is one element */
        if (gl_px_type_error(format, type) == GL_INVALID_ENUM) {
            ls_error(c, GL_INVALID_ENUM);   /* not in force: the type is no type */
            return NULL;
        }
        n = n ? 1u : 0u;                /* a pairing error is the replayed command's */
        s = gl_px_esize(type);
    }
    if (type == GL_BITMAP ? (format != GL_COLOR_INDEX && format != GL_STENCIL_INDEX) : (!n || !s)) {
        ls_error(c, GL_INVALID_ENUM);
        return NULL;
    }
    a = ps->alignment > 0 ? (u32)ps->alignment : 1u;
    l = ps->row_length > 0 ? (u32)ps->row_length : (u32)w;
    skip_px = ps->skip_pixels > 0 ? (u32)ps->skip_pixels : 0u;
    skip_rows = ps->skip_rows > 0 ? (u32)ps->skip_rows : 0u;
    if (type == GL_BITMAP) {            /* 3.6.3: rows of ceil(l / 8a) alignment units */
        stride = (u64)a * (((u64)l + 8u * a - 1u) / (8u * a));
        row = ((u64)(u32)w + 7u) / 8u;
    } else {                            /* rows of n l elements, padded to the alignment if an element is smaller */
        stride = (u64)n * l * s;
        if (s < a) stride = (stride + a - 1u) / a * a;
        row = (u64)(u32)w * n * s;
    }
    /* the images' rows apart and the images skipped (1.2.1 3.8.1) */
    img_rows = three && ps->image_height > 0 ? (u64)(u32)ps->image_height : (u64)(u32)h;
    skip_img = three && ps->skip_images > 0 ? (u64)(u32)ps->skip_images : 0u;
    /* each factor bounded before the product (w, h and d of 2^31 would wrap it) */
    total = row > IMG_BYTES || (row && (u64)(u32)h > IMG_BYTES / row) ? IMG_BYTES + 1ull : row * (u32)h;
    if (total <= IMG_BYTES) total = total && (u64)(u32)d > IMG_BYTES / total ? IMG_BYTES + 1ull : total * (u32)d;
    if (total > IMG_BYTES) {
        gl_list_node(c, op, ~0u);       /* marks the list: no memory */
        return NULL;
    }
    if (!(p = gl_list_node(c, op, nscal + 1u + ((u32)total + 3u) / 4u))) return NULL;
    flags = IMG_HAS;
    if (ps->swap_bytes) flags |= IMG_SWAP;
    if (ps->lsb_first) flags |= IMG_LSB;
    p[nscal] = flags;
    dst = (GLubyte *)(p + nscal + 1u);
    if (total) dst[((u32)total + 3u) / 4u * 4u - 1u] = 0;
    for (k = 0; k < d; k++)
    for (r = 0; r < h; r++) {
        const GLubyte *sr = src + ((skip_img + (u64)(u32)k) * img_rows + skip_rows + (u64)(u32)r) * stride;
        GLubyte *dr = dst + ((u64)(u32)k * (u32)h + (u64)(u32)r) * row;
        if (type != GL_BITMAP) {
            memcpy(dr, sr + (u64)skip_px * n * s, (size_t)row);
        } else if (!(skip_px & 7u)) {
            memcpy(dr, sr + skip_px / 8u, (size_t)row);
        } else {                        /* the row starts inside a byte: bit by bit, in the bit order given */
            u32 i;
            memset(dr, 0, (size_t)row);
            for (i = 0; i < (u32)w; i++) {
                u32 sb = skip_px + i;
                u32 sm = ps->lsb_first ? 1u << (sb & 7u) : 0x80u >> (sb & 7u);
                if (sr[sb / 8u] & sm) dr[i / 8u] |= (GLubyte)(ps->lsb_first ? 1u << (i & 7u) : 0x80u >> (i & 7u));
            }
        }
    }
    return p;
}

static u32 *ls_image(struct gl_context *c, u32 op, u32 nscal, GLsizei w, GLsizei h, GLenum format, GLenum type,
                     const GLvoid *pixels)
{
    return ls_image3(c, op, nscal, w, h, 1, format, type, pixels, 0);
}

/* replay: the image of a node (NULL: none) and the unpack state it is
 * read under; the caller puts `saved` back after the command */
static const GLvoid *img_begin(struct gl_context *c, const u32 *a, u32 nscal, struct gl_pixelstore *saved)
{
    u32 flags = a[nscal];
    *saved = c->unpack;
    c->unpack.row_length = c->unpack.skip_rows = c->unpack.skip_pixels = 0;
    c->unpack.skip_images = c->unpack.image_height = 0;     /* a 3D image's images follow each other */
    c->unpack.alignment = 1;
    c->unpack.swap_bytes = (GLboolean)((flags & IMG_SWAP) ? GL_TRUE : GL_FALSE);
    c->unpack.lsb_first = (GLboolean)((flags & IMG_LSB) ? GL_TRUE : GL_FALSE);
    return (flags & IMG_HAS) ? (const GLvoid *)(a + nscal + 1u) : NULL;
}

/* 5.4: a glTexImage1D/2D/3D of its own proxy target is executed when
 * called, not compiled: 1D with GL_PROXY_TEXTURE_1D, 2D with _2D or the
 * cube map's, 3D with _3D (while their targets are in force). Any other
 * pairing is compiled, so its GL_INVALID_ENUM comes when the list runs
 * (as Mesa's dlist.c save_TexImage1D/3D) */
static int ls_proxy(GLenum target, int dims)
{
    if (dims == 1) return target == GL_PROXY_TEXTURE_1D;
    if (dims == 2) return target == GL_PROXY_TEXTURE_2D || (target == GL_PROXY_TEXTURE_CUBE_MAP_ARB && gl_has_cube());
    return target == GL_PROXY_TEXTURE_3D && gl_has_tex3d();
}

int gl_ls_TexImage1D(struct gl_context *c, GLenum target, GLint level, GLint components, GLsizei width, GLint border,
                     GLenum format, GLenum type, const GLvoid *pixels)
{
    u32 *p;
    if (ls_proxy(target, 1)) return 0;
    p = ls_image(c, GL_LO_TexImage1D, 7, width, 1, format, type, pixels);
    if (p) {
        p[0] = target;
        p[1] = (u32)level;
        p[2] = (u32)components;
        p[3] = (u32)width;
        p[4] = (u32)border;
        p[5] = format;
        p[6] = type;
    }
    return GL_LS_DONE(c);
}

int gl_ls_TexImage2D(struct gl_context *c, GLenum target, GLint level, GLint components, GLsizei width, GLsizei height,
                     GLint border, GLenum format, GLenum type, const GLvoid *pixels)
{
    u32 *p;
    if (ls_proxy(target, 2)) return 0;
    p = ls_image(c, GL_LO_TexImage2D, 8, width, height, format, type, pixels);
    if (p) {
        p[0] = target;
        p[1] = (u32)level;
        p[2] = (u32)components;
        p[3] = (u32)width;
        p[4] = (u32)height;
        p[5] = (u32)border;
        p[6] = format;
        p[7] = type;
    }
    return GL_LS_DONE(c);
}

int gl_ls_TexSubImage1D(struct gl_context *c, GLenum target, GLint level, GLint xoffset, GLsizei width, GLenum format,
                        GLenum type, const GLvoid *pixels)
{
    u32 *p = ls_image(c, GL_LO_TexSubImage1D, 6, width, 1, format, type, pixels);
    if (p) {
        p[0] = target;
        p[1] = (u32)level;
        p[2] = (u32)xoffset;
        p[3] = (u32)width;
        p[4] = format;
        p[5] = type;
    }
    return GL_LS_DONE(c);
}

int gl_ls_TexSubImage2D(struct gl_context *c, GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei width,
                        GLsizei height, GLenum format, GLenum type, const GLvoid *pixels)
{
    u32 *p = ls_image(c, GL_LO_TexSubImage2D, 8, width, height, format, type, pixels);
    if (p) {
        p[0] = target;
        p[1] = (u32)level;
        p[2] = (u32)xoffset;
        p[3] = (u32)yoffset;
        p[4] = (u32)width;
        p[5] = (u32)height;
        p[6] = format;
        p[7] = type;
    }
    return GL_LS_DONE(c);
}

int gl_ls_DrawPixels(struct gl_context *c, GLsizei width, GLsizei height, GLenum format, GLenum type,
                     const GLvoid *pixels)
{
    u32 *p;
    if (!pixels) return GL_LS_DONE(c);  /* nothing to draw from */
    p = ls_image(c, GL_LO_DrawPixels, 4, width, height, format, type, pixels);
    if (p) {
        p[0] = (u32)width;
        p[1] = (u32)height;
        p[2] = format;
        p[3] = type;
    }
    return GL_LS_DONE(c);
}

/* a bitmap is a GL_COLOR_INDEX image of type GL_BITMAP (3.7); without
 * one the command only moves the raster position */
int gl_ls_Bitmap(struct gl_context *c, GLsizei width, GLsizei height, GLfloat xorig, GLfloat yorig, GLfloat xmove,
                 GLfloat ymove, const GLubyte *bitmap)
{
    u32 *p = ls_image(c, GL_LO_Bitmap, 6, width, height, GL_COLOR_INDEX, GL_BITMAP, bitmap);
    if (p) {
        p[0] = (u32)width;
        p[1] = (u32)height;
        p[2] = gl_fui(xorig);
        p[3] = gl_fui(yorig);
        p[4] = gl_fui(xmove);
        p[5] = gl_fui(ymove);
    }
    return GL_LS_DONE(c);
}

/* the stipple is a 32 x 32 bitmap unpacked like glBitmap's (3.5.2) */
int gl_ls_PolygonStipple(struct gl_context *c, const GLubyte *mask)
{
    if (mask) ls_image(c, GL_LO_PolygonStipple, 0, 32, 32, GL_COLOR_INDEX, GL_BITMAP, mask);
    return GL_LS_DONE(c);
}

/* ------------------------------------------------------------ pixel maps, evaluator maps */

/* glPixelMap{f,ui,us}v: the values as given (3.6.3); a size no map can
 * have is the command's GL_INVALID_VALUE when the list runs */
static int ls_pixel_map(struct gl_context *c, u32 op, GLenum map, GLint mapsize, const GLvoid *values, u32 esize)
{
    u32 *p;
    if (mapsize < 0 || mapsize > GL_PIXEL_MAP_MAX) {
        ls_error(c, GL_INVALID_VALUE);
        return GL_LS_DONE(c);
    }
    if (!values && mapsize) return GL_LS_DONE(c);
    if ((p = gl_list_node(c, op, 2u + ((u32)mapsize * esize + 3u) / 4u)) != NULL) {
        p[0] = map;
        p[1] = (u32)mapsize;
        if (mapsize) memcpy(p + 2, values, (u32)mapsize * esize);
    }
    return GL_LS_DONE(c);
}

int gl_ls_PixelMapfv(struct gl_context *c, GLenum map, GLint mapsize, const GLfloat *values)
{
    return ls_pixel_map(c, GL_LO_PixelMapfv, map, mapsize, values, sizeof(GLfloat));
}

int gl_ls_PixelMapuiv(struct gl_context *c, GLenum map, GLint mapsize, const GLuint *values)
{
    return ls_pixel_map(c, GL_LO_PixelMapuiv, map, mapsize, values, sizeof(GLuint));
}

int gl_ls_PixelMapusv(struct gl_context *c, GLenum map, GLint mapsize, const GLushort *values)
{
    return ls_pixel_map(c, GL_LO_PixelMapusv, map, mapsize, values, sizeof(GLushort));
}

/* the values a control point of an evaluator target has (table 5.1); 0: no target */
static u32 map_comps(GLenum target)
{
    switch (target) {
    case GL_MAP1_VERTEX_3: case GL_MAP2_VERTEX_3: case GL_MAP1_NORMAL: case GL_MAP2_NORMAL:
    case GL_MAP1_TEXTURE_COORD_3: case GL_MAP2_TEXTURE_COORD_3:
        return 3;
    case GL_MAP1_VERTEX_4: case GL_MAP2_VERTEX_4: case GL_MAP1_COLOR_4: case GL_MAP2_COLOR_4:
    case GL_MAP1_TEXTURE_COORD_4: case GL_MAP2_TEXTURE_COORD_4:
        return 4;
    case GL_MAP1_INDEX: case GL_MAP2_INDEX: case GL_MAP1_TEXTURE_COORD_1: case GL_MAP2_TEXTURE_COORD_1: return 1;
    case GL_MAP1_TEXTURE_COORD_2: case GL_MAP2_TEXTURE_COORD_2: return 2;
    }
    return 0;
}

/* value k of the control point at `at` (floats or doubles) */
static GLfloat map_value(const GLvoid *points, int dbl, u64 at, u32 k)
{
    if (dbl) {
        GLdouble d;
        memcpy(&d, (const GLubyte *)points + (at + k) * sizeof(GLdouble), sizeof d);
        return (GLfloat)d;
    } else {
        GLfloat f;
        memcpy(&f, (const GLubyte *)points + (at + k) * sizeof(GLfloat), sizeof f);
        return f;
    }
}

/* glMap1{f,d} (5.1): the control points copied out of the client's
 * stride into `order` points of the target's size, as floats (the d form
 * is saved as the f form); arguments no map can have are the command's
 * error when the list runs. `two`: glMap2 with the v arguments. */
static int ls_map(struct gl_context *c, int two, int dbl, GLenum target, GLfloat u1, GLfloat u2, GLint ustride,
                  GLint uorder, GLfloat v1, GLfloat v2, GLint vstride, GLint vorder, const GLvoid *points)
{
    u32 k = map_comps(target), i, j, n, *p;
    GLfloat *f;
    if (two ? (target < GL_MAP2_COLOR_4 || target > GL_MAP2_VERTEX_4) :
              (target < GL_MAP1_COLOR_4 || target > GL_MAP1_VERTEX_4))
        k = 0;
    if (!k) {
        ls_error(c, GL_INVALID_ENUM);
        return GL_LS_DONE(c);
    }
    if (uorder < 1 || uorder > GL_EVAL_ORDER || ustride < (GLint)k ||
        (two && (vorder < 1 || vorder > GL_EVAL_ORDER || vstride < (GLint)k))) {
        ls_error(c, GL_INVALID_VALUE);
        return GL_LS_DONE(c);
    }
    if (!points) return GL_LS_DONE(c);
    if (!two) vorder = 1;
    n = (u32)uorder * (u32)vorder * k;
    if (!(p = gl_list_node(c, two ? GL_LO_Map2f : GL_LO_Map1f, (two ? 9u : 5u) + n))) return GL_LS_DONE(c);
    p[0] = target;
    p[1] = gl_fui(u1);
    p[2] = gl_fui(u2);
    if (two) {
        p[3] = k * (u32)vorder;         /* the copy's strides: point (i, j) at (i * vorder + j) * k */
        p[4] = (u32)uorder;
        p[5] = gl_fui(v1);
        p[6] = gl_fui(v2);
        p[7] = k;
        p[8] = (u32)vorder;
        f = (GLfloat *)(void *)(p + 9);
    } else {
        p[3] = k;
        p[4] = (u32)uorder;
        f = (GLfloat *)(void *)(p + 5);
    }
    for (i = 0; i < (u32)uorder; i++)
        for (j = 0; j < (u32)vorder; j++) {
            u64 at = (u64)i * (u32)ustride + (two ? (u64)j * (u32)vstride : 0u);
            u32 e;
            for (e = 0; e < k; e++) {
                GLfloat x = map_value(points, dbl, at, e);
                memcpy(f++, &x, sizeof x);
            }
        }
    return GL_LS_DONE(c);
}

int gl_ls_Map1f(struct gl_context *c, GLenum target, GLfloat u1, GLfloat u2, GLint stride, GLint order,
                const GLfloat *points)
{
    return ls_map(c, 0, 0, target, u1, u2, stride, order, 0.0f, 0.0f, 0, 0, points);
}

int gl_ls_Map1d(struct gl_context *c, GLenum target, GLdouble u1, GLdouble u2, GLint stride, GLint order,
                const GLdouble *points)
{
    return ls_map(c, 0, 1, target, (GLfloat)u1, (GLfloat)u2, stride, order, 0.0f, 0.0f, 0, 0, points);
}

int gl_ls_Map2f(struct gl_context *c, GLenum target, GLfloat u1, GLfloat u2, GLint ustride, GLint uorder, GLfloat v1,
                GLfloat v2, GLint vstride, GLint vorder, const GLfloat *points)
{
    return ls_map(c, 1, 0, target, u1, u2, ustride, uorder, v1, v2, vstride, vorder, points);
}

int gl_ls_Map2d(struct gl_context *c, GLenum target, GLdouble u1, GLdouble u2, GLint ustride, GLint uorder,
                GLdouble v1, GLdouble v2, GLint vstride, GLint vorder, const GLdouble *points)
{
    return ls_map(c, 1, 1, target, (GLfloat)u1, (GLfloat)u2, ustride, uorder, (GLfloat)v1, (GLfloat)v2, vstride,
                  vorder, points);
}

/* ------------------------------------------------------------ the v forms' counts (gl_list.h) */

/* What each v form reads of its array for pname, exactly as the command
 * does (state.c, tex.c, light.c, texgen.c): a name the command does not
 * know is saved with what the command would read and refused by it when
 * the list runs. */
u32 gl_ln_fog(GLenum pname) { return pname == GL_FOG_COLOR ? 4u : 1u; }
u32 gl_ln_texparam(GLenum pname) { return pname == GL_TEXTURE_BORDER_COLOR ? 4u : 1u; }
u32 gl_ln_texenv(GLenum pname) { return pname == GL_TEXTURE_ENV_COLOR ? 4u : 1u; }
u32 gl_ln_lightmodel(GLenum pname) { return pname == GL_LIGHT_MODEL_AMBIENT ? 4u : 1u; }
u32 gl_ln_texgen(GLenum pname) { return pname == GL_TEXTURE_GEN_MODE ? 1u : 4u; }
/* glPointParameterfv (GL 1.4 3.3): the attenuation's three, one otherwise */
u32 gl_ln_point(GLenum pname) { return pname == GL_POINT_DISTANCE_ATTENUATION ? 3u : 1u; }

u32 gl_ln_light(GLenum pname)
{
    switch (pname) {
    case GL_AMBIENT: case GL_DIFFUSE: case GL_SPECULAR: case GL_POSITION: return 4;
    case GL_SPOT_DIRECTION: return 3;
    case GL_SPOT_EXPONENT: case GL_SPOT_CUTOFF: case GL_CONSTANT_ATTENUATION: case GL_LINEAR_ATTENUATION:
    case GL_QUADRATIC_ATTENUATION:
        return 1;
    }
    return 0;
}

u32 gl_ln_material(GLenum pname)
{
    switch (pname) {
    case GL_AMBIENT: case GL_DIFFUSE: case GL_SPECULAR: case GL_EMISSION: case GL_AMBIENT_AND_DIFFUSE: return 4;
    case GL_COLOR_INDEXES: return 3;
    case GL_SHININESS: return 1;
    }
    return 0;
}

/* ------------------------------------------------------------ vertex arrays */

/* 2.8: glArrayElement(i) is the edge flag, texture coordinates, colour,
 * secondary colour, index, normal, fog coordinate and vertex of element i
 * of the enabled arrays; in a list it is those commands with the values
 * the arrays have now */
static void ls_element(struct gl_context *c, u32 i)
{
    struct gl_arr_elem e;
    u32 u;
    gl_arr_element(c, i, &e);
    if (e.has & (1u << GL_ARR_EDGE)) gl_ls_EdgeFlag(c, e.edge);
    for (u = 0; u < GL_TEX_UNITS; u++)
        if (e.has & (1u << (GL_ARR_TEX0 + u))) {
            if (u) gl_ls_MultiTexCoord4fARB(c, GL_TEXTURE0_ARB + u, e.tc[u][0], e.tc[u][1], e.tc[u][2], e.tc[u][3]);
            else gl_ls_TexCoord4f(c, e.tc[0][0], e.tc[0][1], e.tc[0][2], e.tc[0][3]);
        }
    if (e.has & (1u << GL_ARR_COLOR)) gl_ls_Color4f(c, e.color[0], e.color[1], e.color[2], e.color[3]);
    if (e.has & (1u << GL_ARR_SCOLOR)) gl_ls_SecondaryColor3f(c, e.scolor[0], e.scolor[1], e.scolor[2]);
    if (e.has & (1u << GL_ARR_INDEX)) gl_ls_Indexf(c, e.index);
    if (e.has & (1u << GL_ARR_NORMAL)) gl_ls_Normal3f(c, e.normal[0], e.normal[1], e.normal[2]);
    if (e.has & (1u << GL_ARR_FOG)) gl_ls_FogCoordf(c, e.fog);
    if (e.has & (1u << GL_ARR_VERTEX)) gl_ls_Vertex4f(c, e.pos[0], e.pos[1], e.pos[2], e.pos[3]);
}

int gl_ls_ArrayElement(struct gl_context *c, GLint i)
{
    if (i >= 0) ls_element(c, (u32)i);
    return GL_LS_DONE(c);
}

/* glDrawArrays, glDrawElements, glDrawRangeElements (2.8): glBegin(mode),
 * the elements, glEnd; without a vertex array no vertices, and the other
 * arrays' values are left out (2.8 leaves the current values undefined
 * after these commands) */
static int ls_draw(struct gl_context *c, GLenum mode, GLsizei count, GLenum itype, const GLvoid *idx, GLint first,
                   int bad_range)
{
    u32 *p, i;
    if (mode > GL_POLYGON || (itype && itype != GL_UNSIGNED_BYTE && itype != GL_UNSIGNED_SHORT &&
                              itype != GL_UNSIGNED_INT)) {
        ls_error(c, GL_INVALID_ENUM);
        return GL_LS_DONE(c);
    }
    if (count < 0 || first < 0 || bad_range) {
        ls_error(c, GL_INVALID_VALUE);
        return GL_LS_DONE(c);
    }
    if (!(p = gl_list_node(c, LO_DRAW_BEGIN, 2))) return GL_LS_DONE(c);
    p[0] = gl_entry_cur;
    p[1] = mode;
    if (c->arr[GL_ARR_VERTEX].on && (!itype || idx))
        for (i = 0; i < (u32)count && !c->list.build->oom; i++) {
            u32 e = (u32)first + i;
            if (itype == GL_UNSIGNED_BYTE) {
                e = ((const GLubyte *)idx)[i];
            } else if (itype == GL_UNSIGNED_SHORT) {
                GLushort s;
                memcpy(&s, (const GLubyte *)idx + 2u * (u64)i, 2);
                e = s;
            } else if (itype == GL_UNSIGNED_INT) {
                memcpy(&e, (const GLubyte *)idx + 4u * (u64)i, 4);
            }
            ls_element(c, e);
        }
    gl_list_node(c, LO_DRAW_END, 0);
    return GL_LS_DONE(c);
}

int gl_ls_DrawArrays(struct gl_context *c, GLenum mode, GLint first, GLsizei count)
{
    return ls_draw(c, mode, count, 0, NULL, first, 0);
}

int gl_ls_DrawElements(struct gl_context *c, GLenum mode, GLsizei count, GLenum type, const GLvoid *indices)
{
    return ls_draw(c, mode, count, type ? type : 1u, indices, 0, 0);
}

int gl_ls_DrawRangeElements(struct gl_context *c, GLenum mode, GLuint start, GLuint end, GLsizei count, GLenum type,
                            const GLvoid *indices)
{
    return ls_draw(c, mode, count, type ? type : 1u, indices, 0, end < start);
}

/* ------------------------------------------------------------ glCallList, glCallLists */

/* name i of glCallLists' array as its offset from the list base (5.4:
 * the types of table 5.2; a float is rounded down, the *_BYTES are
 * unsigned bytes, the first the most significant); 0: no such type */
static int ls_offset(GLenum type, const GLvoid *lists, u32 i, GLuint *out)
{
    const GLubyte *b = (const GLubyte *)lists;
    switch (type) {
    case GL_BYTE: *out = (GLuint)(GLint)((const GLbyte *)lists)[i]; return 1;
    case GL_UNSIGNED_BYTE: *out = b[i]; return 1;
    case GL_SHORT: { GLshort v; memcpy(&v, b + 2u * (u64)i, 2); *out = (GLuint)(GLint)v; return 1; }
    case GL_UNSIGNED_SHORT: { GLushort v; memcpy(&v, b + 2u * (u64)i, 2); *out = v; return 1; }
    case GL_INT: case GL_UNSIGNED_INT: memcpy(out, b + 4u * (u64)i, 4); return 1;
    case GL_FLOAT: {
        GLfloat f;
        GLint v;
        memcpy(&f, b + 4u * (u64)i, 4);
        v = (GLint)f;
        if ((GLfloat)v > f) v--;
        *out = (GLuint)v;
        return 1;
    }
    case GL_2_BYTES: b += 2u * (u64)i; *out = (GLuint)b[0] << 8 | b[1]; return 1;
    case GL_3_BYTES: b += 3u * (u64)i; *out = (GLuint)b[0] << 16 | (GLuint)b[1] << 8 | b[2]; return 1;
    case GL_4_BYTES: b += 4u * (u64)i; *out = (GLuint)b[0] << 24 | (GLuint)b[1] << 16 | (GLuint)b[2] << 8 | b[3]; return 1;
    }
    return 0;
}

static int ls_type_ok(GLenum type)
{
    return (type >= GL_BYTE && type <= GL_FLOAT) || (type >= GL_2_BYTES && type <= GL_4_BYTES);
}

/* the names are copied as their offsets; the base is the one at the run */
int gl_ls_CallLists(struct gl_context *c, GLsizei n, GLenum type, const GLvoid *lists)
{
    u32 *p, i;
    if (n < 0) {
        ls_error(c, GL_INVALID_VALUE);
        return GL_LS_DONE(c);
    }
    if (!ls_type_ok(type)) {
        ls_error(c, GL_INVALID_ENUM);
        return GL_LS_DONE(c);
    }
    if (!n || !lists) return GL_LS_DONE(c);
    if (!(p = gl_list_node(c, GL_LO_CallLists, (u32)n > GL_LS_NMAX ? ~0u : 1u + (u32)n))) return GL_LS_DONE(c);
    p[0] = (u32)n;
    for (i = 0; i < (u32)n; i++) ls_offset(type, lists, i, p + 1 + i);
    return GL_LS_DONE(c);
}

static void ls_run(struct gl_context *c, const struct gl_listbody *b);

/* Runs list `name`; one that is not defined does nothing and is no error
 * (5.4), inside glBegin/glEnd too. Lists nest GL_LIST_NESTING deep: a
 * call below that is ignored (5.4: the limit ends a recursion). */
static void call_list(struct gl_context *c, GLuint name)
{
    struct gl_list *l = ns_find(c->list.ns, name);
    struct gl_listbody *b;
    u32 entry = gl_entry_cur;
    if (!l || !(b = l->body)) return;
    if (c->list.depth >= GL_LIST_NESTING) {
        if (!(c->logged & GL_LOG_NESTING)) {
            c->logged |= GL_LOG_NESTING;
            gl_log("glCallList: display list %u called %u lists deep: ignored (GL_MAX_LIST_NESTING)", name,
                   c->list.depth);
        }
        return;
    }
    b->refs++;                          /* the body outlives its name while it runs */
    c->list.depth++;
    ls_run(c, b);
    c->list.depth--;
    body_unref(b);
    gl_entry_cur = entry;
}

void gli_CallList(struct gl_context *c, GLuint list)
{
    call_list(c, list);
}

void gli_CallLists(struct gl_context *c, GLsizei n, GLenum type, const GLvoid *lists)
{
    GLuint off = 0;
    u32 i;
    if (n < 0) {
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    if (!ls_type_ok(type)) {
        gl_error_enum(c, type, (GLenum)n);
        return;
    }
    if (!lists) return;
    for (i = 0; i < (u32)n; i++) {
        ls_offset(type, lists, i, &off);
        call_list(c, c->list.base + off);
    }
}

/* ------------------------------------------------------------ GL 1.2 and 1.3's images */

/* GL 1.2's 3D images (docs/history/plans/gl13-plan.md WP3): w x h x d under the
 * unpack state of the moment, image height and skip images included
 * (ls_image3) */
int gl_ls_TexImage3D(struct gl_context *c, GLenum target, GLint level, GLint internalformat, GLsizei width,
                     GLsizei height, GLsizei depth, GLint border, GLenum format, GLenum type, const GLvoid *pixels)
{
    u32 *p;
    if (ls_proxy(target, 3)) return 0;
    p = ls_image3(c, GL_LO_TexImage3D, 9, width, height, depth, format, type, pixels, 1);
    if (p) {
        p[0] = target;
        p[1] = (u32)level;
        p[2] = (u32)internalformat;
        p[3] = (u32)width;
        p[4] = (u32)height;
        p[5] = (u32)depth;
        p[6] = (u32)border;
        p[7] = format;
        p[8] = type;
    }
    return GL_LS_DONE(c);
}

int gl_ls_TexSubImage3D(struct gl_context *c, GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint zoffset,
                        GLsizei width, GLsizei height, GLsizei depth, GLenum format, GLenum type, const GLvoid *pixels)
{
    u32 *p = ls_image3(c, GL_LO_TexSubImage3D, 10, width, height, depth, format, type, pixels, 1);
    if (p) {
        p[0] = target;
        p[1] = (u32)level;
        p[2] = (u32)xoffset;
        p[3] = (u32)yoffset;
        p[4] = (u32)zoffset;
        p[5] = (u32)width;
        p[6] = (u32)height;
        p[7] = (u32)depth;
        p[8] = format;
        p[9] = type;
    }
    return GL_LS_DONE(c);
}

/* GL_EXT_paletted_texture's tables (docs/history/plans/paletted.md G9): the data
 * copied under the unpack state as a 1D image of `width` (`count`)
 * pixels. glColorTableEXT of a proxy target is executed when called, not
 * compiled (P 5.4) */
int gl_ls_ColorTableEXT(struct gl_context *c, GLenum target, GLenum internalFormat, GLsizei width, GLenum format,
                        GLenum type, const GLvoid *table)
{
    u32 *p;
    if (target == GL_PROXY_TEXTURE_1D || target == GL_PROXY_TEXTURE_2D || target == GL_PROXY_TEXTURE_3D ||
        target == GL_PROXY_TEXTURE_CUBE_MAP_ARB)
        return 0;
    p = ls_image(c, GL_LO_ColorTableEXT, 5, width, 1, format, type, table);
    if (p) {
        p[0] = target;
        p[1] = internalFormat;
        p[2] = (u32)width;
        p[3] = format;
        p[4] = type;
    }
    return GL_LS_DONE(c);
}

int gl_ls_ColorSubTableEXT(struct gl_context *c, GLenum target, GLsizei start, GLsizei count, GLenum format,
                           GLenum type, const GLvoid *data)
{
    u32 *p = ls_image(c, GL_LO_ColorSubTableEXT, 5, count, 1, format, type, data);
    if (p) {
        p[0] = target;
        p[1] = (u32)start;
        p[2] = (u32)count;
        p[3] = format;
        p[4] = type;
    }
    return GL_LS_DONE(c);
}

/* GL 1.3's compressed images (3.8.3; docs/history/plans/gl13-plan.md WP6): the
 * scalar words, then a flag (1: data given) and imageSize bytes of the
 * data as given (no pixel store applies to a compressed image). The
 * command is replayed as compiled, so every error of it comes at the run
 * (under GL_COMPILE_AND_EXECUTE also now): a negative imageSize keeps no
 * data and is the replay's GL_INVALID_VALUE. NULL: nothing to fill in */
static u32 *ls_cimage(struct gl_context *c, u32 op, u32 nscal, GLsizei size, const GLvoid *data)
{
    u32 bytes = data && size > 0 ? (u32)size : 0u, *p;
    if (bytes > IMG_BYTES) {
        gl_list_node(c, op, ~0u);       /* marks the list: no memory */
        return NULL;
    }
    if (!(p = gl_list_node(c, op, nscal + 1u + (bytes + 3u) / 4u))) return NULL;
    p[nscal] = data ? IMG_HAS : 0u;
    if (bytes) {
        ((GLubyte *)(p + nscal + 1u))[(bytes + 3u) / 4u * 4u - 1u] = 0;
        memcpy(p + nscal + 1u, data, bytes);
    }
    return p;
}

static const GLvoid *cimage_of(const u32 *a, u32 nscal)
{
    return (a[nscal] & IMG_HAS) ? (const GLvoid *)(a + nscal + 1u) : NULL;
}

int gl_ls_CompressedTexImage3D(struct gl_context *c, GLenum target, GLint level, GLenum internalformat, GLsizei width,
                               GLsizei height, GLsizei depth, GLint border, GLsizei imageSize, const GLvoid *data)
{
    u32 *p = ls_cimage(c, GL_LO_CompressedTexImage3D, 8, imageSize, data);
    if (p) {
        p[0] = target;
        p[1] = (u32)level;
        p[2] = internalformat;
        p[3] = (u32)width;
        p[4] = (u32)height;
        p[5] = (u32)depth;
        p[6] = (u32)border;
        p[7] = (u32)imageSize;
    }
    return GL_LS_DONE(c);
}

int gl_ls_CompressedTexImage2D(struct gl_context *c, GLenum target, GLint level, GLenum internalformat, GLsizei width,
                               GLsizei height, GLint border, GLsizei imageSize, const GLvoid *data)
{
    u32 *p = ls_cimage(c, GL_LO_CompressedTexImage2D, 7, imageSize, data);
    if (p) {
        p[0] = target;
        p[1] = (u32)level;
        p[2] = internalformat;
        p[3] = (u32)width;
        p[4] = (u32)height;
        p[5] = (u32)border;
        p[6] = (u32)imageSize;
    }
    return GL_LS_DONE(c);
}

int gl_ls_CompressedTexImage1D(struct gl_context *c, GLenum target, GLint level, GLenum internalformat, GLsizei width,
                               GLint border, GLsizei imageSize, const GLvoid *data)
{
    u32 *p = ls_cimage(c, GL_LO_CompressedTexImage1D, 6, imageSize, data);
    if (p) {
        p[0] = target;
        p[1] = (u32)level;
        p[2] = internalformat;
        p[3] = (u32)width;
        p[4] = (u32)border;
        p[5] = (u32)imageSize;
    }
    return GL_LS_DONE(c);
}

int gl_ls_CompressedTexSubImage3D(struct gl_context *c, GLenum target, GLint level, GLint xoffset, GLint yoffset,
                                  GLint zoffset, GLsizei width, GLsizei height, GLsizei depth, GLenum format,
                                  GLsizei imageSize, const GLvoid *data)
{
    u32 *p = ls_cimage(c, GL_LO_CompressedTexSubImage3D, 10, imageSize, data);
    if (p) {
        p[0] = target;
        p[1] = (u32)level;
        p[2] = (u32)xoffset;
        p[3] = (u32)yoffset;
        p[4] = (u32)zoffset;
        p[5] = (u32)width;
        p[6] = (u32)height;
        p[7] = (u32)depth;
        p[8] = format;
        p[9] = (u32)imageSize;
    }
    return GL_LS_DONE(c);
}

int gl_ls_CompressedTexSubImage2D(struct gl_context *c, GLenum target, GLint level, GLint xoffset, GLint yoffset,
                                  GLsizei width, GLsizei height, GLenum format, GLsizei imageSize, const GLvoid *data)
{
    u32 *p = ls_cimage(c, GL_LO_CompressedTexSubImage2D, 8, imageSize, data);
    if (p) {
        p[0] = target;
        p[1] = (u32)level;
        p[2] = (u32)xoffset;
        p[3] = (u32)yoffset;
        p[4] = (u32)width;
        p[5] = (u32)height;
        p[6] = format;
        p[7] = (u32)imageSize;
    }
    return GL_LS_DONE(c);
}

int gl_ls_CompressedTexSubImage1D(struct gl_context *c, GLenum target, GLint level, GLint xoffset, GLsizei width,
                                  GLenum format, GLsizei imageSize, const GLvoid *data)
{
    u32 *p = ls_cimage(c, GL_LO_CompressedTexSubImage1D, 6, imageSize, data);
    if (p) {
        p[0] = target;
        p[1] = (u32)level;
        p[2] = (u32)xoffset;
        p[3] = (u32)width;
        p[4] = format;
        p[5] = (u32)imageSize;
    }
    return GL_LS_DONE(c);
}

/* ------------------------------------------------------------ GL 1.4's multiple draws */

/* glMultiDrawArrays, glMultiDrawElements (GL 1.4 2.8; arrays.c): the draws
 * they make, each range whose count is above 0 compiled as glDrawArrays'
 * or glDrawElements' (ls_draw: glBegin, the elements' values of this
 * moment, glEnd); a negative primcount, a mode or a type the command
 * refuses is one error node, raised when the list runs, as the command
 * raises it (nothing drawn then) */
static int ls_multi_ok(struct gl_context *c, GLenum mode, GLenum itype, GLsizei primcount)
{
    if (primcount < 0) {
        ls_error(c, GL_INVALID_VALUE);
        return 0;
    }
    if (mode > GL_POLYGON || (itype && itype != GL_UNSIGNED_BYTE && itype != GL_UNSIGNED_SHORT &&
                              itype != GL_UNSIGNED_INT)) {
        ls_error(c, GL_INVALID_ENUM);
        return 0;
    }
    return 1;
}

int gl_ls_MultiDrawArrays(struct gl_context *c, GLenum mode, const GLint *first, const GLsizei *count,
                          GLsizei drawcount)
{
    GLsizei i;
    if (ls_multi_ok(c, mode, 0, drawcount) && first && count)
        for (i = 0; i < drawcount && !c->list.build->oom; i++)
            if (count[i] > 0) ls_draw(c, mode, count[i], 0, NULL, first[i], 0);
    return GL_LS_DONE(c);
}

int gl_ls_MultiDrawElements(struct gl_context *c, GLenum mode, const GLsizei *count, GLenum type,
                            const GLvoid *const *indices, GLsizei drawcount)
{
    GLsizei i;
    if (ls_multi_ok(c, mode, type ? type : 1u, drawcount) && count && indices)
        for (i = 0; i < drawcount && !c->list.build->oom; i++)
            if (count[i] > 0 && indices[i]) ls_draw(c, mode, count[i], type, indices[i], 0, 0);
    return GL_LS_DONE(c);
}

/* ------------------------------------------------------------ replay */

/* the hand-written commands' nodes (a: the argument words) */
static void ls_replay_custom(struct gl_context *c, u32 op, const u32 *a)
{
    struct gl_pixelstore saved;
    const GLvoid *img;
    switch (op) {
    case GL_LO_CallLists:
        gli_CallLists(c, (GLsizei)a[0], GL_UNSIGNED_INT, a + 1);
        break;
    case GL_LO_TexImage1D:
        img = img_begin(c, a, 7, &saved);
        gli_TexImage1D(c, a[0], (GLint)a[1], (GLint)a[2], (GLsizei)a[3], (GLint)a[4], a[5], a[6], img);
        c->unpack = saved;
        break;
    case GL_LO_TexImage2D:
        img = img_begin(c, a, 8, &saved);
        gli_TexImage2D(c, a[0], (GLint)a[1], (GLint)a[2], (GLsizei)a[3], (GLsizei)a[4], (GLint)a[5], a[6], a[7], img);
        c->unpack = saved;
        break;
    case GL_LO_TexSubImage1D:
        img = img_begin(c, a, 6, &saved);
        gli_TexSubImage1D(c, a[0], (GLint)a[1], (GLint)a[2], (GLsizei)a[3], a[4], a[5], img);
        c->unpack = saved;
        break;
    case GL_LO_TexSubImage2D:
        img = img_begin(c, a, 8, &saved);
        gli_TexSubImage2D(c, a[0], (GLint)a[1], (GLint)a[2], (GLint)a[3], (GLsizei)a[4], (GLsizei)a[5], a[6], a[7],
                          img);
        c->unpack = saved;
        break;
    case GL_LO_DrawPixels:
        img = img_begin(c, a, 4, &saved);
        gli_DrawPixels(c, (GLsizei)a[0], (GLsizei)a[1], a[2], a[3], img);
        c->unpack = saved;
        break;
    case GL_LO_Bitmap:
        img = img_begin(c, a, 6, &saved);
        gli_Bitmap(c, (GLsizei)a[0], (GLsizei)a[1], gl_lf(a[2]), gl_lf(a[3]), gl_lf(a[4]), gl_lf(a[5]),
                   (const GLubyte *)img);
        c->unpack = saved;
        break;
    case GL_LO_PolygonStipple:
        img = img_begin(c, a, 0, &saved);
        gli_PolygonStipple(c, (const GLubyte *)img);
        c->unpack = saved;
        break;
    case GL_LO_PixelMapfv:
        gli_PixelMapfv(c, a[0], (GLint)a[1], (const GLfloat *)(const void *)(a + 2));
        break;
    case GL_LO_PixelMapuiv:
        gli_PixelMapuiv(c, a[0], (GLint)a[1], (const GLuint *)(a + 2));
        break;
    case GL_LO_PixelMapusv:
        gli_PixelMapusv(c, a[0], (GLint)a[1], (const GLushort *)(const void *)(a + 2));
        break;
    case GL_LO_Map1f:
        gli_Map1f(c, a[0], gl_lf(a[1]), gl_lf(a[2]), (GLint)a[3], (GLint)a[4], (const GLfloat *)(const void *)(a + 5));
        break;
    case GL_LO_Map2f:
        gli_Map2f(c, a[0], gl_lf(a[1]), gl_lf(a[2]), (GLint)a[3], (GLint)a[4], gl_lf(a[5]), gl_lf(a[6]), (GLint)a[7],
                  (GLint)a[8], (const GLfloat *)(const void *)(a + 9));
        break;
    case GL_LO_TexImage3D:
        img = img_begin(c, a, 9, &saved);
        gli_TexImage3D(c, a[0], (GLint)a[1], (GLint)a[2], (GLsizei)a[3], (GLsizei)a[4], (GLsizei)a[5], (GLint)a[6], a[7],
                       a[8], img);
        c->unpack = saved;
        break;
    case GL_LO_ColorTableEXT:
        img = img_begin(c, a, 5, &saved);
        gli_ColorTableEXT(c, a[0], a[1], (GLsizei)a[2], a[3], a[4], img);
        c->unpack = saved;
        break;
    case GL_LO_ColorSubTableEXT:
        img = img_begin(c, a, 5, &saved);
        gli_ColorSubTableEXT(c, a[0], (GLsizei)a[1], (GLsizei)a[2], a[3], a[4], img);
        c->unpack = saved;
        break;
    case GL_LO_TexSubImage3D:
        img = img_begin(c, a, 10, &saved);
        gli_TexSubImage3D(c, a[0], (GLint)a[1], (GLint)a[2], (GLint)a[3], (GLint)a[4], (GLsizei)a[5], (GLsizei)a[6],
                          (GLsizei)a[7], a[8], a[9], img);
        c->unpack = saved;
        break;
    case GL_LO_CompressedTexImage3D:
        gli_CompressedTexImage3D(c, a[0], (GLint)a[1], a[2], (GLsizei)a[3], (GLsizei)a[4], (GLsizei)a[5], (GLint)a[6],
                                 (GLsizei)a[7], cimage_of(a, 8));
        break;
    case GL_LO_CompressedTexImage2D:
        gli_CompressedTexImage2D(c, a[0], (GLint)a[1], a[2], (GLsizei)a[3], (GLsizei)a[4], (GLint)a[5], (GLsizei)a[6],
                                 cimage_of(a, 7));
        break;
    case GL_LO_CompressedTexImage1D:
        gli_CompressedTexImage1D(c, a[0], (GLint)a[1], a[2], (GLsizei)a[3], (GLint)a[4], (GLsizei)a[5], cimage_of(a, 6));
        break;
    case GL_LO_CompressedTexSubImage3D:
        gli_CompressedTexSubImage3D(c, a[0], (GLint)a[1], (GLint)a[2], (GLint)a[3], (GLint)a[4], (GLsizei)a[5],
                                    (GLsizei)a[6], (GLsizei)a[7], a[8], (GLsizei)a[9], cimage_of(a, 10));
        break;
    case GL_LO_CompressedTexSubImage2D:
        gli_CompressedTexSubImage2D(c, a[0], (GLint)a[1], (GLint)a[2], (GLint)a[3], (GLsizei)a[4], (GLsizei)a[5], a[6],
                                    (GLsizei)a[7], cimage_of(a, 8));
        break;
    case GL_LO_CompressedTexSubImage1D:
        gli_CompressedTexSubImage1D(c, a[0], (GLint)a[1], (GLint)a[2], (GLsizei)a[3], a[4], (GLsizei)a[5],
                                    cimage_of(a, 6));
        break;
    }
}

static void ls_run(struct gl_context *c, const struct gl_listbody *b)
{
    const struct ls_chunk *ch;
    int skip = 0;                       /* inside an array draw that was refused */
    for (ch = b->first; ch; ch = ch->next) {
        const u32 *p = ch->w, *end = ch->w + ch->used;
        while (p < end) {
            u32 op = p[0] & 0xffffu, n = p[0] >> 16;
            p++;
            if (n == 0xffffu) n = *p++;
            if (skip) {
                if (op == LO_DRAW_END) skip = 0;
            } else if (op < GL_LO_COUNT) {
                gl_entry_cur = gl_lo_entry[op];     /* an error's log line names the command */
                if (!gl_list_replay_fixed(c, op, p)) ls_replay_custom(c, op, p);
            } else if (op == LO_ERROR) {
                gl_entry_cur = p[0];
                gl_error(c, p[1]);
            } else if (op == LO_DRAW_BEGIN) {
                gl_entry_cur = p[0];
                if (c->in_begin) {
                    gl_error(c, GL_INVALID_OPERATION);
                    skip = 1;
                } else {
                    gli_Begin(c, p[1]);
                }
            } else if (op == LO_DRAW_END) {
                gli_End(c);
            }
            p += n;
        }
    }
}

/* ------------------------------------------------------------ for the tests (gl_list.h) */

/* node i of list `name`: its opcode, argument words and where they are;
 * NULL: the list has no such node. *total (if not NULL): the list's
 * words, *chunks its chunks. */
const u32 *gl_list_peek(const struct gl_context *c, GLuint name, u32 i, u32 *op, u32 *words, u32 *total, u32 *chunks)
{
    const struct gl_list *l = ns_find(c->list.ns, name);
    const struct ls_chunk *ch;
    const u32 *found = NULL;
    u32 k = 0;
    if (total) *total = 0;
    if (chunks) *chunks = 0;
    if (!l || !l->body) return NULL;
    for (ch = l->body->first; ch; ch = ch->next) {
        const u32 *p = ch->w, *end = ch->w + ch->used;
        if (total) *total += ch->used;
        if (chunks) (*chunks)++;
        while (p < end) {
            u32 o = p[0] & 0xffffu, n = p[0] >> 16;
            p++;
            if (n == 0xffffu) n = *p++;
            if (k++ == i) {
                *op = o;
                *words = n;
                found = p;
            }
            p += n;
        }
    }
    return found;
}

/* ------------------------------------------------------------ hooks (gl_int.h) */

int gl_list_context_init(struct gl_context *c)
{
    struct gl_listns *ns = (struct gl_listns *)gl_alloc(sizeof *ns);
    if (!ns) return 1;
    memset(ns, 0, sizeof *ns);
    ns->refs = 1;
    ns->next_gen = 1;
    c->list.ns = ns;
    return 0;
}

void gl_list_context_fini(struct gl_context *c)
{
    build_drop(c);
    ns_unref(c->list.ns);
    c->list.ns = NULL;
}

/* the lists in c's namespace (DrvShareLists refuses a second context that has some) */
u32 gl_list_count(const struct gl_context *c)
{
    return c->list.ns ? c->list.ns->nlists : 0;
}

/* DrvShareLists: b takes a's namespace, under the rule of the textures
 * (tex.c gl_tex_share): refused if b has lists of its own */
int gl_list_share(struct gl_context *a, struct gl_context *b)
{
    if (a->list.ns == b->list.ns) return 0;
    if (b->list.ns->nlists) {
        gl_log("share lists: the second context has %u display lists of its own: refused", b->list.ns->nlists);
        return 1;
    }
    ns_unref(b->list.ns);
    b->list.ns = a->list.ns;
    a->list.ns->refs++;
    return 0;
}

int gl_list_get(struct gl_context *c, GLenum pname, struct gl_val *r)
{
    switch (pname) {
    case GL_LIST_BASE: gl_set1(r, GL_K_ENUM, (GLdouble)c->list.base); return 1;
    case GL_LIST_INDEX: gl_set1(r, GL_K_ENUM, (GLdouble)c->list.index); return 1;
    case GL_LIST_MODE: gl_set1(r, GL_K_ENUM, (GLdouble)c->list.mode); return 1;
    }
    return 0;
}
