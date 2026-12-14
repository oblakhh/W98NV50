/* SPDX-License-Identifier: MIT */
/*
 * arrays.c - vertex arrays (GL 1.1 2.8; docs/history/plans/opengl-plan.md 4.5,
 * step G8): the client arrays and their state, glArrayElement,
 * glDrawArrays, glDrawElements, glDrawRangeElements (GL 1.2's name, which
 * GL_EXT_draw_range_elements gives with an EXT suffix), GL 1.4's
 * glMultiDrawArrays and glMultiDrawElements (GL_EXT_multi_draw_arrays),
 * glInterleavedArrays, and GL_EXT_compiled_vertex_array's locked arrays.
 *
 * A draw copies what it uses into the vertex ring and lets the hardware
 * fetch it there, one vertex array per input of the fixed-function vertex
 * program, as the Direct3D HAL binds its streams (hal32/d3d/draw.c
 * bind_streams: array a for attribute a, offset 0, the array's address at
 * the element). The element range a draw reads is [sub, hi]: the indices'
 * range (scanned with hal32/d3d/idx.h, or glDrawRangeElements' own), and
 * the indices go inline into the pushbuffer less sub (VB_ELEMENT_U32, or
 * pairs in VB_ELEMENT_U16 for byte and short indices), as the HAL sends
 * them. An array the hardware can fetch as it is (floats of 2 or 3
 * positions, 2 to 4 texture coordinates, 3 of a normal (G21), colours in 4
 * unsigned bytes in RGBA order; 4-byte aligned, a stride below 4 KiB) is
 * copied byte for byte at the client's stride, and arrays interleaved in
 * one block are copied once; every other is converted on the CPU: a
 * position to 3 floats, or 4 where the array has a w (the vertex program
 * takes it: shader/frontend/keys.h ffvs_key.gl_pos_w), a colour to 4 bytes as glColor rounds it (table 2.6 and the
 * clamp of 2.13.9), a normal to 3 floats (table 2.6), texture coordinates
 * to s, t, r, q (G21: an array of four is divided by q per fragment,
 * ffmap.c). Only the formats the card fetches for gl/ or the HAL are
 * used: 32-bit floats of 1 to 4 components, 8_8_8_8 UNORM and GL 1.4's
 * 8_8_8 UNORM (below). An input whose array is off takes
 * the current value as a constant attribute (VTX_ATTR, the HAL's way for a
 * missing diffuse colour); without the vertex array nothing is drawn
 * (2.8).
 *
 * GL 1.4's secondary colour and fog coordinate arrays (2.8;
 * docs/history/plans/gl14-plan.md WP5, H7): a secondary colour of three unsigned
 * bytes is fetched as it is (8_8_8 UNORM: the fetch fills alpha with 1,
 * which nothing reads, 3.9), of four (taken beyond table 2.4, below) as
 * 8_8_8_8 UNORM, any other type converted to four bytes as
 * glSecondaryColor rounds it; a fog coordinate of floats is fetched as it
 * is (32 FLOAT, the HAL's one-float texture coordinates' format), doubles
 * converted to floats; both under the same alignment and stride rules as
 * the others. The vertex program reads them only where they matter
 * (ffmap.c: GL_COLOR_SUM without lighting, fog from the fog coordinate).
 *
 * Locked arrays (GL_EXT_compiled_vertex_array): the arrays enabled at
 * glLockArraysEXT are copied for the locked range at the first draw that
 * uses them and the copy is reused by every later draw inside the range
 * while the array's pointer, size, type and stride are what they were and
 * its ring segment has not been taken again (Quake III draws the same
 * positions once a shader stage, tr_shade.c, and enables and changes its
 * colour and texture coordinate arrays after the lock: those are not
 * locked and are copied by each draw). A draw with an index outside the
 * locked range copies as an unlocked one. A gl*Pointer call or
 * glEnable/DisableClientState for a locked array under the lock drops its
 * copy, also when it names the address the array had: the next draw copies
 * the array again. The extension leaves a locked array's changed contents
 * undefined, and the Quake III engine relies on this much: its fog pass
 * (tr_shade.c RB_FogPass) fills tess.svars.colors, which the single pass
 * before it had enabled at the lock, with the fog's colour and calls
 * glColorPointer with the same address; a copy reused there drew Return to
 * Castle Wolfenstein's fogged models in the fog texture with their
 * lighting's colours (docs/software.md, 2026-11-17).
 *
 * One draw's copies take at most one ring segment (DRAW_MAX bytes), so
 * they lie in at most two consecutive segments and never take back one
 * the same draw wrote; a draw that needs more is drawn as glBegin,
 * glArrayElement for each index, glEnd would be (imm.c's layout, the
 * primitive's vertices one after the other, logged once).
 *
 * A copy is not read back: the ring is VRAM mapped write-combined through
 * BAR1, and the copy is there before the GPU can fetch it because the
 * kick that hands the draw over runs pushbuf/pb.c pb_flush_writes first (a
 * full barrier, PB_WMB, which empties the write-combining buffers, and a
 * read through BAR1, which returns only after the writes before it) and
 * only then writes IB_PUT; the HAL's vtx_copy (hal32/d3d/vtx.h) relies on
 * the same. Until docs/history/plans/gl-perf-plan.md GP1 (2026-11-16) every
 * copy read its last byte back, an uncached read of about 1.1 to 1.9 us in the
 * VM: 9 % of Unreal Tournament 2003's fly-by, 14 % of Unreal Tournament
 * 436's intro, 42 % of Quake 2's demo1 (GP0's profiles, docs/software.md).
 */
#include "gl_int.h"
#include "idx.h"
#include "hw/nv50_3d.h"
#include "nv50_classes.h"
#include "ir/ir.h"

#define S3D NV50_SUBCH_3D

#define FMT_F2  (NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_32_32 | NV50_3D_VERTEX_ARRAY_ATTRIB_TYPE_FLOAT)
#define FMT_F3  (NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_32_32_32 | NV50_3D_VERTEX_ARRAY_ATTRIB_TYPE_FLOAT)
#define FMT_F4  (NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_32_32_32_32 | NV50_3D_VERTEX_ARRAY_ATTRIB_TYPE_FLOAT)
#define FMT_UB4 (NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_8_8_8_8 | NV50_3D_VERTEX_ARRAY_ATTRIB_TYPE_UNORM)   /* R, G, B, A */
#define FMT_UB3 (NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_8_8_8 | NV50_3D_VERTEX_ARRAY_ATTRIB_TYPE_UNORM)     /* R, G, B (H7) */
#define FMT_F1  (NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_32 | NV50_3D_VERTEX_ARRAY_ATTRIB_TYPE_FLOAT)
#define FMT_CONST 0x7e080010u           /* FLOAT 32_32_32_32 CONST: the latest VTX_ATTR value (g3d_init) */

#define DRAW_MAX (3u << 20)             /* the ring bytes one draw may copy (below a segment's 4 MiB) */

static void m1(struct pb *p, u32 mthd, u32 v)
{
    pb_method1(p, S3D, mthd, v);
}

/* ------------------------------------------------------------ state */

static u32 type_size(GLenum t)
{
    switch (t) {
    case GL_BYTE: case GL_UNSIGNED_BYTE: return 1;
    case GL_SHORT: case GL_UNSIGNED_SHORT: return 2;
    case GL_INT: case GL_UNSIGNED_INT: case GL_FLOAT: return 4;
    case GL_DOUBLE: return 8;
    }
    return 0;
}

void gl_arrays_init(struct gl_context *c)
{
    u32 a;
    memset(c->arr, 0, sizeof c->arr);
    memset(c->lk, 0, sizeof c->lk);
    for (a = 0; a < GL_ARR_COUNT; a++) {       /* table 6.6: size 4, GL_FLOAT, stride 0 */
        c->arr[a].size = 4;
        c->arr[a].type = GL_FLOAT;
        c->arr[a].step = 16;
    }
    c->arr[GL_ARR_NORMAL].size = 3;
    c->arr[GL_ARR_NORMAL].step = 12;
    c->arr[GL_ARR_INDEX].size = 1;
    c->arr[GL_ARR_INDEX].step = 4;
    c->arr[GL_ARR_EDGE].size = 1;
    c->arr[GL_ARR_EDGE].type = GL_UNSIGNED_BYTE;   /* GLboolean */
    c->arr[GL_ARR_EDGE].step = 1;
    c->arr[GL_ARR_SCOLOR].size = 3;            /* GL 1.4 table 6.6: 3, GL_FLOAT; the fog coordinate GL_FLOAT */
    c->arr[GL_ARR_SCOLOR].step = 12;
    c->arr[GL_ARR_FOG].size = 1;
    c->arr[GL_ARR_FOG].step = 4;
    c->locked = 0;
    c->lock_first = c->lock_count = c->lock_mask = 0;
    c->client_unit = 0;
}

static void set_array(struct gl_context *c, u32 a, GLint size, GLenum type, GLsizei stride, const GLvoid *ptr)
{
    struct gl_array *r = &c->arr[a];
    r->ptr = (const GLubyte *)ptr;
    r->size = size;
    r->type = type;
    r->stride = stride;
    r->step = stride ? (u32)stride : (u32)size * type_size(type);
    c->lk[a].valid = 0;                 /* specified again under a lock: its copy goes (the file's head) */
}

/* 2.8: a size outside the array's set or a negative stride is
 * GL_INVALID_VALUE, a type outside it GL_INVALID_ENUM */
static int check(struct gl_context *c, GLint size, GLint lo, GLint hi, GLsizei stride, int type_ok)
{
    if (size < lo || size > hi || stride < 0) {
        gl_error(c, GL_INVALID_VALUE);
        return 0;
    }
    if (!type_ok) {
        gl_error(c, GL_INVALID_ENUM);
        return 0;
    }
    return 1;
}

void gli_VertexPointer(struct gl_context *c, GLint size, GLenum type, GLsizei stride, const GLvoid *ptr)
{
    if (check(c, size, 2, 4, stride, type == GL_SHORT || type == GL_INT || type == GL_FLOAT || type == GL_DOUBLE))
        set_array(c, GL_ARR_VERTEX, size, type, stride, ptr);
}

void gli_NormalPointer(struct gl_context *c, GLenum type, GLsizei stride, const GLvoid *ptr)
{
    if (check(c, 3, 3, 3, stride, type == GL_BYTE || type == GL_SHORT || type == GL_INT || type == GL_FLOAT ||
                                  type == GL_DOUBLE))
        set_array(c, GL_ARR_NORMAL, 3, type, stride, ptr);
}

void gli_ColorPointer(struct gl_context *c, GLint size, GLenum type, GLsizei stride, const GLvoid *ptr)
{
    if (check(c, size, 3, 4, stride, type_size(type) != 0))
        set_array(c, GL_ARR_COLOR, size, type, stride, ptr);
}

void gli_IndexPointer(struct gl_context *c, GLenum type, GLsizei stride, const GLvoid *ptr)
{
    /* recorded: no pixel format is colour-index (plan 6), nothing reads it */
    if (check(c, 1, 1, 1, stride, type == GL_UNSIGNED_BYTE || type == GL_SHORT || type == GL_INT ||
                                  type == GL_FLOAT || type == GL_DOUBLE))
        set_array(c, GL_ARR_INDEX, 1, type, stride, ptr);
}

void gli_TexCoordPointer(struct gl_context *c, GLint size, GLenum type, GLsizei stride, const GLvoid *ptr)
{
    if (check(c, size, 1, 4, stride, type == GL_SHORT || type == GL_INT || type == GL_FLOAT || type == GL_DOUBLE))
        set_array(c, GL_ARR_TEX0 + c->client_unit, size, type, stride, ptr);
}

void gli_EdgeFlagPointer(struct gl_context *c, GLsizei stride, const GLvoid *ptr)
{
    if (stride < 0) {
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    set_array(c, GL_ARR_EDGE, 1, GL_UNSIGNED_BYTE, stride, ptr);
}

/* glSecondaryColorPointer, glFogCoordPointer (GL 1.4 2.8, table 2.4; the
 * EXT names derive from them, glext.in): a secondary colour of any of the
 * colour's types, a fog coordinate of floats or doubles; a negative stride
 * or a size outside the set GL_INVALID_VALUE, another type GL_INVALID_ENUM
 * (Mesa's varray.c, whose size check comes first too). Table 2.4 gives
 * the secondary colour size 3 alone; a deliberate deviation takes 4 too,
 * as Mesa and the later versions do (its RGB used, the fourth component
 * read and never used, 3.9): a program that passes 4 would otherwise keep
 * a stale or NULL pointer and fault where it enables the array. Client
 * state, executed at once inside a list (5.4) */
void gli_SecondaryColorPointer(struct gl_context *c, GLint size, GLenum type, GLsizei stride, const GLvoid *pointer)
{
    if (check(c, size, 3, 4, stride, type_size(type) != 0))
        set_array(c, GL_ARR_SCOLOR, size, type, stride, pointer);
}

void gli_FogCoordPointer(struct gl_context *c, GLenum type, GLsizei stride, const GLvoid *pointer)
{
    if (check(c, 1, 1, 1, stride, type == GL_FLOAT || type == GL_DOUBLE))
        set_array(c, GL_ARR_FOG, 1, type, stride, pointer);
}

/* the client array of glEnableClientState's name; -1: none (GL 1.4's two
 * while their feature is in force) */
static int array_of(const struct gl_context *c, GLenum a)
{
    switch (a) {
    case GL_VERTEX_ARRAY: return GL_ARR_VERTEX;
    case GL_NORMAL_ARRAY: return GL_ARR_NORMAL;
    case GL_COLOR_ARRAY: return GL_ARR_COLOR;
    case GL_INDEX_ARRAY: return GL_ARR_INDEX;
    case GL_EDGE_FLAG_ARRAY: return GL_ARR_EDGE;
    case GL_TEXTURE_COORD_ARRAY: return (int)(GL_ARR_TEX0 + c->client_unit);
    case GL_SECONDARY_COLOR_ARRAY: return gl_has_scolor() ? GL_ARR_SCOLOR : -1;
    case GL_FOG_COORDINATE_ARRAY: return gl_has_fogcoord() ? GL_ARR_FOG : -1;
    }
    return -1;
}

static void client_state(struct gl_context *c, GLenum a, int on)
{
    int i = array_of(c, a);
    if (i < 0) {
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
    c->arr[i].on = (u8)on;
    c->lk[i].valid = 0;
}

void gli_EnableClientState(struct gl_context *c, GLenum a) { client_state(c, a, 1); }
void gli_DisableClientState(struct gl_context *c, GLenum a) { client_state(c, a, 0); }

int gl_client_enabled(const struct gl_context *c, GLenum a, GLboolean *on)
{
    int i = array_of(c, a);
    if (i < 0) return 0;
    *on = c->arr[i].on ? GL_TRUE : GL_FALSE;
    return 1;
}

/* the state of table 6.6 for glGet: 0 if pname is none of it */
int gl_array_query(const struct gl_context *c, GLenum pname, GLint *v)
{
    const struct gl_array *t = &c->arr[GL_ARR_TEX0 + c->client_unit];
    switch (pname) {
    case GL_VERTEX_ARRAY_SIZE: *v = c->arr[GL_ARR_VERTEX].size; return 1;
    case GL_VERTEX_ARRAY_TYPE: *v = (GLint)c->arr[GL_ARR_VERTEX].type; return 1;
    case GL_VERTEX_ARRAY_STRIDE: *v = c->arr[GL_ARR_VERTEX].stride; return 1;
    case GL_NORMAL_ARRAY_TYPE: *v = (GLint)c->arr[GL_ARR_NORMAL].type; return 1;
    case GL_NORMAL_ARRAY_STRIDE: *v = c->arr[GL_ARR_NORMAL].stride; return 1;
    case GL_COLOR_ARRAY_SIZE: *v = c->arr[GL_ARR_COLOR].size; return 1;
    case GL_COLOR_ARRAY_TYPE: *v = (GLint)c->arr[GL_ARR_COLOR].type; return 1;
    case GL_COLOR_ARRAY_STRIDE: *v = c->arr[GL_ARR_COLOR].stride; return 1;
    case GL_INDEX_ARRAY_TYPE: *v = (GLint)c->arr[GL_ARR_INDEX].type; return 1;
    case GL_INDEX_ARRAY_STRIDE: *v = c->arr[GL_ARR_INDEX].stride; return 1;
    case GL_TEXTURE_COORD_ARRAY_SIZE: *v = t->size; return 1;
    case GL_TEXTURE_COORD_ARRAY_TYPE: *v = (GLint)t->type; return 1;
    case GL_TEXTURE_COORD_ARRAY_STRIDE: *v = t->stride; return 1;
    case GL_EDGE_FLAG_ARRAY_STRIDE: *v = c->arr[GL_ARR_EDGE].stride; return 1;
    /* GL 1.4 table 6.6 while the features are in force */
    case GL_SECONDARY_COLOR_ARRAY_SIZE: case GL_SECONDARY_COLOR_ARRAY_TYPE: case GL_SECONDARY_COLOR_ARRAY_STRIDE:
        if (!gl_has_scolor()) return 0;
        *v = pname == GL_SECONDARY_COLOR_ARRAY_SIZE ? c->arr[GL_ARR_SCOLOR].size
           : pname == GL_SECONDARY_COLOR_ARRAY_TYPE ? (GLint)c->arr[GL_ARR_SCOLOR].type : c->arr[GL_ARR_SCOLOR].stride;
        return 1;
    case GL_FOG_COORDINATE_ARRAY_TYPE: case GL_FOG_COORDINATE_ARRAY_STRIDE:
        if (!gl_has_fogcoord()) return 0;
        *v = pname == GL_FOG_COORDINATE_ARRAY_TYPE ? (GLint)c->arr[GL_ARR_FOG].type : c->arr[GL_ARR_FOG].stride;
        return 1;
    case GL_ARRAY_ELEMENT_LOCK_FIRST_EXT:
        if (!gl_caps_has_ext("GL_EXT_compiled_vertex_array")) return 0;
        *v = (GLint)c->lock_first;
        return 1;
    case GL_ARRAY_ELEMENT_LOCK_COUNT_EXT:
        if (!gl_caps_has_ext("GL_EXT_compiled_vertex_array")) return 0;
        *v = (GLint)c->lock_count;
        return 1;
    }
    return 0;
}

void gli_GetPointerv(struct gl_context *c, GLenum pname, GLvoid **params)
{
    int i = -1;
    GL_OUTSIDE(c);
    switch (pname) {
    case GL_VERTEX_ARRAY_POINTER: i = GL_ARR_VERTEX; break;
    case GL_NORMAL_ARRAY_POINTER: i = GL_ARR_NORMAL; break;
    case GL_COLOR_ARRAY_POINTER: i = GL_ARR_COLOR; break;
    case GL_INDEX_ARRAY_POINTER: i = GL_ARR_INDEX; break;
    case GL_TEXTURE_COORD_ARRAY_POINTER: i = (int)(GL_ARR_TEX0 + c->client_unit); break;
    case GL_EDGE_FLAG_ARRAY_POINTER: i = GL_ARR_EDGE; break;
    case GL_SECONDARY_COLOR_ARRAY_POINTER: if (gl_has_scolor()) i = GL_ARR_SCOLOR; break;
    case GL_FOG_COORDINATE_ARRAY_POINTER: if (gl_has_fogcoord()) i = GL_ARR_FOG; break;
    case GL_FEEDBACK_BUFFER_POINTER: case GL_SELECTION_BUFFER_POINTER:   /* select.c's */
        if (params) *params = gl_select_pointer(c, pname);
        return;
    }
    if (i < 0) {
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
    if (params) *params = (GLvoid *)c->arr[i].ptr;
}

/* GL_TEXTUREi below GL_MAX_TEXTURE_UNITS (gl_units) */
void gli_ClientActiveTextureARB(struct gl_context *c, GLenum texture)
{
    if (texture < GL_TEXTURE0_ARB || texture >= GL_TEXTURE0_ARB + gl_units()) {
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
    c->client_unit = texture - GL_TEXTURE0_ARB;
}

/* 2.8, table 2.5: the arrays of an interleaved format at stride (0: the
 * format's own size); the texture coordinates are the client unit's */
void gli_InterleavedArrays(struct gl_context *c, GLenum format, GLsizei stride, const GLvoid *pointer)
{
    /* st, sc, sv: sizes; tc: colour type; pc, pn, pv: offsets; s: the size (in bytes) */
    static const struct { GLenum f; u8 st, sc, sv, en; GLenum tc; u8 pc, pn, pv, s; } t[14] = {
        { GL_V2F, 0, 0, 2, 0, 0, 0, 0, 0, 8 },
        { GL_V3F, 0, 0, 3, 0, 0, 0, 0, 0, 12 },
        { GL_C4UB_V2F, 0, 4, 2, 0, GL_UNSIGNED_BYTE, 0, 0, 4, 12 },
        { GL_C4UB_V3F, 0, 4, 3, 0, GL_UNSIGNED_BYTE, 0, 0, 4, 16 },
        { GL_C3F_V3F, 0, 3, 3, 0, GL_FLOAT, 0, 0, 12, 24 },
        { GL_N3F_V3F, 0, 0, 3, 1, 0, 0, 0, 12, 24 },
        { GL_C4F_N3F_V3F, 0, 4, 3, 1, GL_FLOAT, 0, 16, 28, 40 },
        { GL_T2F_V3F, 2, 0, 3, 0, 0, 0, 0, 8, 20 },
        { GL_T4F_V4F, 4, 0, 4, 0, 0, 0, 0, 16, 32 },
        { GL_T2F_C4UB_V3F, 2, 4, 3, 0, GL_UNSIGNED_BYTE, 8, 0, 12, 24 },
        { GL_T2F_C3F_V3F, 2, 3, 3, 0, GL_FLOAT, 8, 0, 20, 32 },
        { GL_T2F_N3F_V3F, 2, 0, 3, 1, 0, 0, 8, 20, 32 },
        { GL_T2F_C4F_N3F_V3F, 2, 4, 3, 1, GL_FLOAT, 8, 24, 36, 48 },
        { GL_T4F_C4F_N3F_V4F, 4, 4, 4, 1, GL_FLOAT, 16, 32, 44, 60 },
    };
    const GLubyte *p = (const GLubyte *)pointer;
    u32 i;
    if (stride < 0) {
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    for (i = 0; i < 14 && t[i].f != format; i++) { }
    if (i == 14) {
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
    if (!stride) stride = t[i].s;
    c->arr[GL_ARR_EDGE].on = 0;
    c->arr[GL_ARR_INDEX].on = 0;
    c->arr[GL_ARR_SCOLOR].on = 0;           /* GL 1.4 2.8: the secondary colour and fog coordinate arrays too */
    c->arr[GL_ARR_FOG].on = 0;
    c->arr[GL_ARR_TEX0 + c->client_unit].on = t[i].st != 0;
    if (t[i].st) set_array(c, GL_ARR_TEX0 + c->client_unit, t[i].st, GL_FLOAT, stride, p);
    c->arr[GL_ARR_COLOR].on = t[i].sc != 0;
    if (t[i].sc) set_array(c, GL_ARR_COLOR, t[i].sc, t[i].tc, stride, p + t[i].pc);
    c->arr[GL_ARR_NORMAL].on = t[i].en;
    if (t[i].en) set_array(c, GL_ARR_NORMAL, 3, GL_FLOAT, stride, p + t[i].pn);
    c->arr[GL_ARR_VERTEX].on = 1;
    set_array(c, GL_ARR_VERTEX, t[i].sv, GL_FLOAT, stride, p + t[i].pv);
}

/* ------------------------------------------------------------ GL_EXT_compiled_vertex_array */

void gli_LockArraysEXT(struct gl_context *c, GLint first, GLsizei count)
{
    u32 a;
    GL_OUTSIDE(c);
    if (first < 0 || count <= 0) {      /* the extension's rule, Mesa's too: count 0 is refused */
        gl_error_why(c, GL_INVALID_VALUE, "first %d, count %d", (int)first, (int)count);
        return;
    }
    if (c->locked) {
        gl_error_why(c, GL_INVALID_OPERATION, "locked already (first %d, count %d)", (int)c->lock_first, (int)c->lock_count);
        return;
    }
    c->locked = 1;
    c->lock_first = (u32)first;
    c->lock_count = (u32)count;
    c->lock_mask = 0;
    for (a = 0; a < GL_ARR_COUNT; a++) {
        c->lk[a].valid = 0;
        if (c->arr[a].on) c->lock_mask |= 1u << a;
    }
}

void gli_UnlockArraysEXT(struct gl_context *c)
{
    u32 a;
    GL_OUTSIDE(c);
    if (!c->locked) {
        gl_error_why(c, GL_INVALID_OPERATION, "no lock held");
        return;
    }
    c->locked = 0;
    c->lock_first = c->lock_count = c->lock_mask = 0;
    for (a = 0; a < GL_ARR_COUNT; a++) c->lk[a].valid = 0;
}

/* ------------------------------------------------------------ fetching on the CPU */

/* element i of r as floats, (0, 0, 0, 1) where it has no component;
 * normalised (table 2.6) for colours and normals */
static void fetch(const struct gl_array *r, u32 i, int norm, GLfloat o[4])
{
    const GLubyte *p = r->ptr + (u64)i * r->step;
    GLint k;
    o[0] = o[1] = o[2] = 0.0f;
    o[3] = 1.0f;
    for (k = 0; k < r->size && k < 4; k++) {
        switch (r->type) {
        case GL_BYTE: { GLbyte v = ((const GLbyte *)p)[k]; o[k] = norm ? GL_NB(v) : (GLfloat)v; break; }
        case GL_UNSIGNED_BYTE: o[k] = norm ? GL_NUB(p[k]) : (GLfloat)p[k]; break;
        case GL_SHORT: { GLshort v; memcpy(&v, p + 2 * k, 2); o[k] = norm ? GL_NS(v) : (GLfloat)v; break; }
        case GL_UNSIGNED_SHORT: { GLushort v; memcpy(&v, p + 2 * k, 2); o[k] = norm ? GL_NUS(v) : (GLfloat)v; break; }
        case GL_INT: { GLint v; memcpy(&v, p + 4 * k, 4); o[k] = norm ? GL_NI(v) : (GLfloat)v; break; }
        case GL_UNSIGNED_INT: { GLuint v; memcpy(&v, p + 4 * k, 4); o[k] = norm ? GL_NUI(v) : (GLfloat)v; break; }
        case GL_DOUBLE: { GLdouble v; memcpy(&v, p + 8 * k, 8); o[k] = (GLfloat)v; break; }
        default: memcpy(&o[k], p + 4 * k, 4); break;
        }
    }
}

/* element i of the colour array as glColor would store it */
static void fetch_color(const struct gl_array *r, u32 i, GLubyte o[4])
{
    if (r->type == GL_UNSIGNED_BYTE) {
        const GLubyte *p = r->ptr + (u64)i * r->step;
        o[0] = p[0];
        o[1] = p[1];
        o[2] = p[2];
        o[3] = r->size == 4 ? p[3] : 255;
    } else {
        GLfloat f[4];
        u32 k;
        fetch(r, i, 1, f);
        for (k = 0; k < 4; k++) o[k] = gl_ubyte(f[k]);
    }
}

/* element i of a texture coordinate array as vertices take it: s / q, t / q */
static void fetch_tc(const struct gl_array *r, u32 i, GLfloat o[2])
{
    GLfloat f[4];
    fetch(r, i, 0, f);
    if (r->size == 4 && f[3] != 1.0f && f[3] != 0.0f) {
        f[0] /= f[3];
        f[1] /= f[3];
    }
    o[0] = f[0];
    o[1] = f[1];
}

/* element i of the edge flag array (GLboolean bytes) */
static u8 edge_at(const struct gl_context *c, u32 i)
{
    return c->arr[GL_ARR_EDGE].ptr[(u64)i * c->arr[GL_ARR_EDGE].step] ? 1 : 0;
}

/* 2.8: as EdgeFlag, TexCoord, Color, SecondaryColor, Index, Normal,
 * FogCoord and Vertex of element i */
void gli_ArrayElement(struct gl_context *c, GLint i)
{
    u32 u, e = (u32)i;
    GLfloat f[4];
    if (i < 0) return;
    if (c->arr[GL_ARR_EDGE].on) c->edge = edge_at(c, e) ? GL_TRUE : GL_FALSE;
    if (c->arr[GL_ARR_INDEX].on) {      /* as glIndex (E1: kept, nothing draws with it) */
        fetch(&c->arr[GL_ARR_INDEX], e, 0, f);
        c->index = f[0];
    }
    for (u = 0; u < GL_TEX_UNITS; u++)
        if (c->arr[GL_ARR_TEX0 + u].on) {
            fetch(&c->arr[GL_ARR_TEX0 + u], e, 0, f);
            gl_set_texcoord(c, u, f[0], f[1], f[2], f[3]);
        }
    if (c->arr[GL_ARR_COLOR].on) {
        const struct gl_array *r = &c->arr[GL_ARR_COLOR];
        if (r->type == GL_UNSIGNED_BYTE) {
            GLubyte b[4];
            fetch_color(r, e, b);
            gli_Color4ub(c, b[0], b[1], b[2], b[3]);
        } else {
            fetch(r, e, 1, f);
            gli_Color4f(c, f[0], f[1], f[2], f[3]);
        }
    }
    if (c->arr[GL_ARR_SCOLOR].on) {
        fetch(&c->arr[GL_ARR_SCOLOR], e, 1, f);
        gli_SecondaryColor3f(c, f[0], f[1], f[2]);
    }
    if (c->arr[GL_ARR_NORMAL].on) {
        fetch(&c->arr[GL_ARR_NORMAL], e, 1, f);
        gli_Normal3f(c, f[0], f[1], f[2]);
    }
    if (c->arr[GL_ARR_FOG].on) {
        fetch(&c->arr[GL_ARR_FOG], e, 0, f);
        gli_FogCoordf(c, f[0]);
    }
    if (c->arr[GL_ARR_VERTEX].on) {
        fetch(&c->arr[GL_ARR_VERTEX], e, 0, f);
        gli_Vertex4f(c, f[0], f[1], f[2], f[3]);
    }
}

/* one element's attributes as floats (gl_int.h; display lists, selection
 * and feedback): what glArrayElement would give, without its effect */
void gl_arr_element(const struct gl_context *c, u32 i, struct gl_arr_elem *out)
{
    u32 u;
    GLfloat f[4];
    out->has = 0;
    for (u = 0; u < GL_ARR_COUNT; u++)
        if (c->arr[u].on) out->has |= 1u << u;
    for (u = 0; u < GL_TEX_UNITS; u++)
        if (c->arr[GL_ARR_TEX0 + u].on) fetch(&c->arr[GL_ARR_TEX0 + u], i, 0, out->tc[u]);
    if (c->arr[GL_ARR_COLOR].on) {
        const struct gl_array *r = &c->arr[GL_ARR_COLOR];
        if (r->type == GL_UNSIGNED_BYTE) {
            GLubyte b[4];
            fetch_color(r, i, b);
            for (u = 0; u < 4; u++) out->color[u] = GL_NUB(b[u]);
        } else {
            fetch(r, i, 1, out->color);
        }
    }
    if (c->arr[GL_ARR_NORMAL].on) {
        fetch(&c->arr[GL_ARR_NORMAL], i, 1, f);
        memcpy(out->normal, f, sizeof out->normal);
    }
    if (c->arr[GL_ARR_INDEX].on) {
        fetch(&c->arr[GL_ARR_INDEX], i, 0, f);
        out->index = f[0];
    }
    if (c->arr[GL_ARR_EDGE].on) out->edge = edge_at(c, i) ? GL_TRUE : GL_FALSE;
    if (c->arr[GL_ARR_SCOLOR].on) {
        fetch(&c->arr[GL_ARR_SCOLOR], i, 1, out->scolor);
        out->scolor[3] = 1.0f;          /* as glSecondaryColor3 makes it, also of an array of four */
    }
    if (c->arr[GL_ARR_FOG].on) {
        fetch(&c->arr[GL_ARR_FOG], i, 0, f);
        out->fog = f[0];
    }
    if (c->arr[GL_ARR_VERTEX].on) fetch(&c->arr[GL_ARR_VERTEX], i, 0, out->pos);
}

/* ------------------------------------------------------------ the draw */

/* one input of the vertex program as the draw binds it */
struct src {
    u32 attr;                           /* hardware attribute (sh_nv50_varying.hw) */
    s32 arr;                            /* enum gl_arr, -1: a constant */
    GLfloat k[4];                       /* the constant */
    gpu_addr gpu;                       /* where element `sub` is fetched */
    u32 stride, fmt, esize;
    /* a raw copy waiting to be made (raw_copy) */
    int raw;
    const GLubyte *from;                /* element `sub` in client memory */
};

/* the array an input of the vertex program reads, -1: none */
static s32 arr_of(u32 sem, u32 idx)
{
    if (sem == IR_SEM_POSITION && idx == 0) return GL_ARR_VERTEX;
    if (sem == IR_SEM_COLOR && idx == 0) return GL_ARR_COLOR;
    if (sem == IR_SEM_NORMAL && idx == 0) return GL_ARR_NORMAL;
    if (sem == IR_SEM_TEXCOORD && idx < GL_TEX_UNITS) return (s32)(GL_ARR_TEX0 + idx);
    if (sem == IR_SEM_COLOR && idx == 1) return GL_ARR_SCOLOR;     /* GL 1.4 (ffmap.c: the colour sum) */
    if (sem == IR_SEM_FOG && idx == 0) return GL_ARR_FOG;          /* GL 1.4 (ffmap.c: the fog coordinate) */
    return -1;
}

/* the hardware format array a can be fetched in as the client gave it,
 * 0: it is converted */
static u32 raw_fmt(s32 a, const struct gl_array *r, u32 *esize)
{
    if (((size_t)r->ptr & 3u) || (r->step & 3u) || r->step > NV50_3D_VERTEX_ARRAY_FETCH_STRIDE__MASK) return 0;
    if (a == GL_ARR_VERTEX && r->type == GL_FLOAT) {    /* 2 to 4 components: the fetch fills (0, 1) */
        *esize = (u32)r->size * 4;
        return r->size == 2 ? FMT_F2 : r->size == 3 ? FMT_F3 : FMT_F4;
    }
    if (a == GL_ARR_COLOR && r->type == GL_UNSIGNED_BYTE && r->size == 4) {
        *esize = 4;
        return FMT_UB4;
    }
    if (a == GL_ARR_NORMAL && r->type == GL_FLOAT) {
        *esize = 12;
        return FMT_F3;
    }
    if (a == GL_ARR_SCOLOR && r->type == GL_UNSIGNED_BYTE) {     /* GL 1.4; H7 (an array of four: its RGBA) */
        *esize = (u32)r->size;
        return r->size == 4 ? FMT_UB4 : FMT_UB3;
    }
    if (a == GL_ARR_FOG && r->type == GL_FLOAT) {
        *esize = 4;
        return FMT_F1;
    }
    if (a >= GL_ARR_TEX0 && r->type == GL_FLOAT && r->size >= 2) {
        /* every component given: the fetch fills the rest with (0, 0, 0, 1),
         * GL's own (G21: r for cube maps and the texture matrix, q projected) */
        *esize = (u32)r->size * 4;
        return r->size == 2 ? FMT_F2 : r->size == 3 ? FMT_F3 : FMT_F4;
    }
    return 0;
}

/* the converted format of array a: bytes an element */
static u32 conv_fmt(s32 a, u32 *esize)
{
    if (a == GL_ARR_VERTEX || a == GL_ARR_NORMAL) { *esize = 12; return FMT_F3; }
    if (a == GL_ARR_COLOR || a == GL_ARR_SCOLOR) { *esize = 4; return FMT_UB4; }   /* the secondary: alpha 255 */
    if (a == GL_ARR_FOG) { *esize = 4; return FMT_F1; }
    *esize = 16;                        /* texture coordinates: s, t, r, q as floats */
    return FMT_F4;
}

/* elements [sub, sub + n) of array a converted into the ring */
static int convert(struct gl_context *c, s32 a, u32 sub, u32 n, struct src *s)
{
    const struct gl_array *r = &c->arr[a];
    u8 *dst;
    u32 i;
    s->fmt = conv_fmt(a, &s->esize);
    if (a == GL_ARR_VERTEX && r->size == 4) {   /* with its w */
        s->fmt = FMT_F4;
        s->esize = 16;
    }
    s->stride = s->esize;
    if (!(dst = (u8 *)gl_ring_bytes(n * s->esize, &s->gpu))) return 1;
    for (i = 0; i < n; i++, dst += s->esize) {
        if (a == GL_ARR_VERTEX) {
            GLfloat v[4];
            fetch(r, sub + i, 0, v);
            memcpy(dst, v, s->esize);
        } else if (a == GL_ARR_NORMAL) {
            GLfloat v[4];
            fetch(r, sub + i, 1, v);    /* table 2.6's signed conversion of integer normals */
            memcpy(dst, v, 12);
        } else if (a == GL_ARR_COLOR || a == GL_ARR_SCOLOR) {
            fetch_color(r, sub + i, dst);   /* a secondary colour of size 3: its alpha byte 255 */
        } else if (a == GL_ARR_FOG) {
            GLfloat v[4];
            fetch(r, sub + i, 0, v);        /* a double to a float */
            memcpy(dst, v, 4);
        } else {
            GLfloat v[4];
            fetch(r, sub + i, 0, v);    /* (s, t, r, q) with GL's (0, 0, 0, 1) where the array has none */
            memcpy(dst, v, 16);
        }
    }
    return 0;                           /* in VRAM before the kick that hands it over (the header) */
}

/* the raw inputs, n elements each: arrays interleaved in one block (the
 * same stride, starting less than a stride apart) are copied once */
static int raw_copy(struct gl_context *c, struct src *in, u32 nin, u32 n)
{
    u32 i, j;
    for (i = 0; i < nin; i++) {
        const GLubyte *lo, *hi;
        u8 *dst;
        gpu_addr gpu;
        if (!in[i].raw) continue;
        lo = in[i].from;
        hi = in[i].from + (u64)(n - 1) * in[i].stride + in[i].esize;
        for (j = i + 1; j < nin; j++) {
            const GLubyte *e;
            if (!in[j].raw || in[j].stride != in[i].stride) continue;
            if (in[j].from + in[j].stride <= in[i].from || in[j].from >= in[i].from + in[i].stride) continue;
            if (in[j].from < lo) lo = in[j].from;
            e = in[j].from + (u64)(n - 1) * in[j].stride + in[j].esize;
            if (e > hi) hi = e;
        }
        if (!(dst = (u8 *)gl_ring_bytes((u32)(hi - lo), &gpu))) return 1;
        memcpy(dst, lo, (size_t)(hi - lo));
        GL_STAT_ADD(c->stat.raw_kb, c->stat.raw_b, (u32)(hi - lo));
        for (j = i; j < nin; j++) {
            if (!in[j].raw || in[j].stride != in[i].stride || in[j].from < lo ||
                in[j].from + (u64)(n - 1) * in[j].stride + in[j].esize > hi)
                continue;
            in[j].gpu = gpu + (u64)(in[j].from - lo);
            in[j].raw = 0;
        }
    }
    return 0;
}

/* array a's copy for the locked range: made now, or the one made by an
 * earlier draw under the same lock */
static int locked_copy(struct gl_context *c, s32 a, struct src *s)
{
    const struct gl_array *r = &c->arr[a];
    struct gl_arr_copy *k = &c->lk[a];
    u32 esize, fmt;
    if (k->valid && k->ptr == r->ptr && k->size == r->size && k->type == r->type && k->step == r->step &&
        gl_scr.ring_gen[k->seg] == k->gen) {
        s->gpu = k->gpu;
        s->stride = k->stride;
        s->fmt = k->fmt;
        s->esize = k->esize;
        c->stat.lock_reuse++;
        return 0;
    }
    if ((fmt = raw_fmt(a, r, &esize)) != 0) {
        u8 *dst;
        u32 bytes = (c->lock_count - 1) * r->step + esize;
        if (!(dst = (u8 *)gl_ring_bytes(bytes, &s->gpu))) return 1;
        memcpy(dst, r->ptr + (u64)c->lock_first * r->step, bytes);
        s->fmt = fmt;
        s->esize = esize;
        s->stride = r->step;
        GL_STAT_ADD(c->stat.lock_kb, c->stat.lock_b, bytes);
    } else if (convert(c, a, c->lock_first, c->lock_count, s)) {
        return 1;
    } else {
        GL_STAT_ADD(c->stat.lock_kb, c->stat.lock_b, c->lock_count * s->esize);
    }
    k->ptr = r->ptr;
    k->size = r->size;
    k->type = r->type;
    k->step = r->step;
    k->gpu = s->gpu;
    k->stride = s->stride;
    k->fmt = s->fmt;
    k->esize = s->esize;
    k->seg = gl_ring_seg(s->gpu);
    k->gen = gl_scr.ring_gen[k->seg];
    k->valid = 1;
    return 0;
}

/* ring bytes the copies of a draw of elements [sub, hi] take, roughly (an
 * upper bound: arrays interleaved in one block count once each, every
 * copy with its alignment), for the choice of DRAW_MAX only */
static u64 copy_bytes(const struct gl_context *c, const struct sh_nv50_info *vi, u32 sub, u32 hi, int lockable)
{
    u64 total = 0;
    u32 k;
    for (k = 0; k < vi->ninput; k++) {
        s32 a = arr_of(vi->in[k].sem, vi->in[k].sem_index);
        const struct gl_array *r;
        u32 esize, n = hi - sub + 1;
        if (a < 0 || !c->arr[a].on) continue;
        r = &c->arr[a];
        if (lockable && (c->lock_mask & (1u << a))) n = c->lock_count;
        if (raw_fmt(a, r, &esize)) total += (u64)n * r->step + 256;
        else total += (u64)n * 16 + 256;
    }
    return total;
}

/* the index of the n-th vertex of a draw: indices of type itype, or
 * first + n */
static u32 index_at(GLenum itype, const void *idx, u32 first, u32 n)
{
    if (!idx) return first + n;
    if (itype == GL_UNSIGNED_BYTE) return ((const GLubyte *)idx)[n];
    if (itype == GL_UNSIGNED_SHORT) return ((const GLushort *)idx)[n];
    return ((const GLuint *)idx)[n];
}

/* vertex k of the draw into slot `slot` of the immediate layout
 * (c->imm_wide: a whole wide vertex, every unit's coordinates, of which
 * the draw copies the layout's part) */
static void expand_vtx(struct gl_context *c, u32 slot, GLenum itype, const void *idx, u32 first, u32 k)
{
    u32 e = index_at(itype, idx, first, k), u;
    if (c->imm_edge) c->ebuf[slot] = c->arr[GL_ARR_EDGE].on ? edge_at(c, e) : (u8)(c->edge ? 1 : 0);
    if (c->imm_wide) {
        struct gl_vtxw *v = (struct gl_vtxw *)c->vbuf + slot;
        fetch(&c->arr[GL_ARR_VERTEX], e, 0, v->pos);
        if (c->arr[GL_ARR_COLOR].on) fetch_color(&c->arr[GL_ARR_COLOR], e, v->col);
        else memcpy(v->col, c->color_ub, 4);
        if (c->arr[GL_ARR_NORMAL].on) {
            GLfloat f[4];
            fetch(&c->arr[GL_ARR_NORMAL], e, 1, f);
            memcpy(v->nrm, f, sizeof v->nrm);
        } else {
            memcpy(v->nrm, c->normal, sizeof v->nrm);
        }
        for (u = 0; u < GL_TEX_UNITS; u++) {      /* all four, as imm.c's wide vertices */
            if (c->arr[GL_ARR_TEX0 + u].on) fetch(&c->arr[GL_ARR_TEX0 + u], e, 0, v->tc[u]);
            else memcpy(v->tc[u], c->tc[u], sizeof v->tc[u]);
        }
        /* GL 1.4: the secondary colour as bytes, the fog coordinate (imm.c's) */
        if (c->arr[GL_ARR_SCOLOR].on) {
            fetch_color(&c->arr[GL_ARR_SCOLOR], e, v->scol);
        } else {
            memcpy(v->scol, c->scolor_ub, 4);
        }
        if (c->arr[GL_ARR_FOG].on) {
            GLfloat f[4];
            fetch(&c->arr[GL_ARR_FOG], e, 0, f);
            v->fog = f[0];
        } else {
            v->fog = c->fogcoord;
        }
    } else {
        struct gl_vtx *v = (struct gl_vtx *)c->vbuf + slot;
        fetch(&c->arr[GL_ARR_VERTEX], e, 0, v->pos);
        if (c->arr[GL_ARR_COLOR].on) fetch_color(&c->arr[GL_ARR_COLOR], e, v->col);
        else memcpy(v->col, c->color_ub, 4);
        for (u = 0; u < 2; u++) {       /* the layout's two sets of texture coordinates */
            GLfloat *tc = u ? v->tc1 : v->tc0;
            if (c->arr[GL_ARR_TEX0 + u].on) {
                fetch_tc(&c->arr[GL_ARR_TEX0 + u], e, tc);
            } else {
                tc[0] = c->tcv[u][0];
                tc[1] = c->tcv[u][1];
            }
        }
    }
}

/* The draw as glBegin, glArrayElement of each index, glEnd would be: the
 * immediate layout (imm.c), for a draw whose copies the ring cannot take
 * at once. Primitives beyond what one ring segment holds go in pieces
 * that draw the same: whole points, lines, triangles and quads; strips
 * overlapping by the vertices their next primitive shares (an even number
 * on, so triangle strips keep their winding); fans and polygons with
 * their first vertex again; a loop as strips and its closing line. */
static void expand(struct gl_context *c, GLenum mode, u32 count, GLenum itype, const void *idx, u32 first)
{
    u32 max, unit = 1, overlap = 0, start = 0, n, i;
    GLenum prim = mode;
    c->imm_wide = (u8)gl_layout_of(gl_ffmap_needs(c), c->src_q);    /* the layout glBegin would take (imm.c) */
    max = (c->imm_wide == GL_LAYOUT_WIDE4 ? GL_VTXW4_MAX : c->imm_wide ? GL_VTXW_MAX : GL_VTX_MAX) & ~3u;
    if (!(c->logged & GL_LOG_ARRBIG)) {
        c->logged |= GL_LOG_ARRBIG;
        gl_log("an array draw of %u vertices copies more than %u KiB: drawn vertex by vertex", count, DRAW_MAX >> 10);
    }
    switch (mode) {
    case GL_LINES: unit = 2; break;
    case GL_TRIANGLES: unit = 3; break;
    case GL_QUADS: unit = 4; break;
    case GL_LINE_STRIP: overlap = 1; break;
    case GL_LINE_LOOP: if (count > max) { prim = GL_LINE_STRIP; overlap = 1; } break;
    case GL_TRIANGLE_STRIP: case GL_QUAD_STRIP: unit = 2; overlap = 2; break;
    case GL_TRIANGLE_FAN: case GL_POLYGON: overlap = 1; break;  /* and the first vertex */
    }
    max = max / unit * unit;
    if (gl_vbuf_reserve(c, count < max ? count : max)) return;
    /* the edge flags where they are drawn (imm.c's buffer; drawn as all
     * TRUE without room for it) */
    c->imm_edge = 0;
    if (gl_edges_drawn(c, mode) && (c->arr[GL_ARR_EDGE].on || !c->edge)) {
        if (c->ecap < c->vcap) {
            u8 *e = (u8 *)gl_alloc(c->vcap);
            if (e) {
                gl_free(c->ebuf);
                c->ebuf = e;
                c->ecap = c->vcap;
            }
        }
        c->imm_edge = c->ecap >= c->vcap;
    }
    for (;;) {
        int fan = (mode == GL_TRIANGLE_FAN || mode == GL_POLYGON) && start > 0;
        u32 o = fan ? 1 : 0;
        n = count - start < max - o ? count - start : max - o;
        if (fan) expand_vtx(c, 0, itype, idx, first, 0);
        for (i = 0; i < n; i++) expand_vtx(c, o + i, itype, idx, first, start + i);
        gl_draw_vertices_ef(c, prim, c->vbuf, gl_whole(prim, n + o), c->imm_wide, c->imm_edge ? c->ebuf : NULL);
        if (start + n >= count) break;
        start += n - overlap;
    }
    if (prim != mode) {                 /* the loop's closing line */
        expand_vtx(c, 0, itype, idx, first, count - 1);
        expand_vtx(c, 1, itype, idx, first, 0);
        gl_draw_vertices(c, GL_LINES, c->vbuf, 2, c->imm_wide);
    }
    c->imm_edge = 0;
}

/* the arrays bound for the inputs in[], element `sub` at their address */
static void bind(const struct src *in, u32 nin, u32 n)
{
    struct pb *p = gl_scr.pb;
    u32 attrib[16], on = 0, k, a;
    for (a = 0; a < 16; a++) attrib[a] = FMT_CONST;
    for (k = 0; k < nin; k++)
        if (in[k].arr >= 0) {
            attrib[in[k].attr] = in[k].fmt | in[k].attr;    /* array a, offset 0 */
            on |= 1u << in[k].attr;
        }
    pb_space(p, 20 + 16 * 8);
    pb_begin(p, S3D, NV50_3D_VERTEX_ARRAY_ATTRIB(0), 16);
    for (a = 0; a < 16; a++) pb_push(p, attrib[a]);
    for (a = 0; a < 16; a++)
        if (!(on & (1u << a))) pb_method1(p, S3D, NV50_3D_VERTEX_ARRAY_FETCH(a), 0);
    for (k = 0; k < nin; k++) {
        const struct src *s = &in[k];
        if (s->arr < 0) {               /* the current value (2.8: an array off) */
            pb_begin(p, S3D, NV50_3D_VTX_ATTR_4F_X(s->attr), 4);
            pb_push(p, gl_fui(s->k[0]));
            pb_push(p, gl_fui(s->k[1]));
            pb_push(p, gl_fui(s->k[2]));
            pb_push(p, gl_fui(s->k[3]));
            continue;
        }
        pb_begin(p, S3D, NV50_3D_VERTEX_ARRAY_FETCH(s->attr), 3);
        pb_push(p, NV50_3D_VERTEX_ARRAY_FETCH_ENABLE | s->stride);
        pb_push64(p, s->gpu);
        pb_begin(p, S3D, NV50_3D_VERTEX_ARRAY_LIMIT_HIGH(s->attr), 2);
        pb_push64(p, s->gpu + (u64)(n - 1) * s->stride + s->esize - 1);
    }
}

/* n indices of type itype inline, each less sub (as the HAL's
 * draw_elements: 32-bit ones in VB_ELEMENT_U32, the others two to a word
 * in VB_ELEMENT_U16, an odd first one through U32; 2047 words a header) */
static void emit_indices(GLenum itype, const void *idx, u32 n, u32 sub)
{
    struct pb *p = gl_scr.pb;
    u32 i = 0, k, j;
    if (itype == GL_UNSIGNED_INT) {
        const u32 *x = (const u32 *)idx;
        while (i < n) {
            k = n - i < 2047 ? n - i : 2047;
            if (!pb_space(p, k + 1)) return;
            pb_begin_ni(p, S3D, NV50_3D_VB_ELEMENT_U32, k);
            idx_pack32((u32 *)&p->base[p->cur], x + i, k, sub);
            p->cur += k;
            i += k;
        }
        return;
    }
    if (n & 1) {
        if (!pb_space(p, 2)) return;
        pb_method1(p, S3D, NV50_3D_VB_ELEMENT_U32, index_at(itype, idx, 0, 0) - sub);
        i = 1;
    }
    while (i < n) {
        k = (n - i) / 2 < 2047 ? (n - i) / 2 : 2047;
        if (!pb_space(p, k + 1)) return;
        pb_begin_ni(p, S3D, NV50_3D_VB_ELEMENT_U16, k);
        if (itype == GL_UNSIGNED_SHORT) {
            idx_pack16((u32 *)&p->base[p->cur], (const u16 *)idx + i, k, sub);
            p->cur += k;
            i += 2 * k;
        } else {
            const GLubyte *x = (const GLubyte *)idx;
            for (j = 0; j < k; j++, i += 2) pb_push(p, (((u32)x[i] - sub) & 0xffffu) | ((u32)x[i + 1] - sub) << 16);
        }
    }
}

/* The draw's vertices with their edge flags (gl_emit_edge_runs, draw.c):
 * the indices less sub, each vertex's flag from the edge flag array or the
 * current flag. Without memory for them the flags are dropped (every
 * edge drawn). */
static void draw_edges(struct gl_context *c, u32 count, GLenum itype, const void *idx, u32 first, u32 sub)
{
    u32 *ix = (u32 *)gl_alloc(count * 5u), k;
    u8 *ef;
    if (!ix) {
        if (idx) emit_indices(itype, idx, count, sub);
        else gl_emit_edge_runs(first - sub, NULL, NULL, count);
        return;
    }
    ef = (u8 *)(ix + count);
    for (k = 0; k < count; k++) {
        u32 e = index_at(itype, idx, first, k);
        ix[k] = e - sub;
        ef[k] = c->arr[GL_ARR_EDGE].on ? edge_at(c, e) : (u8)(c->edge ? 1 : 0);
    }
    gl_emit_edge_runs(0, ix, ef, count);
    gl_free(ix);
}

/* glDrawArrays (idx NULL: vertices first .. first + count - 1) and
 * glDrawElements (count indices of type itype; with a range [lo, hi]
 * known when `ranged`) */
static void draw(struct gl_context *c, GLenum mode, u32 count, GLenum itype, const void *idx, u32 first, int ranged,
                 u32 lo, u32 hi)
{
    struct src in[16];
    const struct gl_prog *vp;
    struct pb *p;
    u32 nin = 0, k, sub, n, segs = 0;
    int lockable, edges;
    if (c->render_mode != GL_RENDER) {  /* selection, feedback: nothing reaches the channel (select.c) */
        gl_select_arrays(c, mode, count, itype, idx, first);
        return;
    }
    if (!c->arr[GL_ARR_VERTEX].on || gl_scr.lost) return;   /* 2.8: no vertex array, no primitives */
    if (!(count = gl_whole(mode, count))) return;
    if (!idx) {
        lo = first;
        hi = first + count - 1;
    } else if (!ranged) {
        if (itype == GL_UNSIGNED_INT) idx_range32((const u32 *)idx, count, &lo, &hi);
        else if (itype == GL_UNSIGNED_SHORT) idx_range16((const u16 *)idx, count, &lo, &hi);
        else {
            const GLubyte *x = (const GLubyte *)idx;
            lo = 255;
            hi = 0;
            for (k = 0; k < count; k++) {
                if (x[k] < lo) lo = x[k];
                if (x[k] > hi) hi = x[k];
            }
        }
    }
    /* the units whose q may not be 1: an array of four components, or the
     * current coordinates where the array is off (projected, ffmap.c) */
    {
        u32 u, q = 0;
        for (u = 0; u < GL_TEX_UNITS; u++) {
            const struct gl_array *r = &c->arr[GL_ARR_TEX0 + u];
            if (r->on ? r->size == 4 : c->tc[u][3] != 1.0f) q |= 1u << u;
        }
        gl_ffmap_src(c, q);
    }
    gl_ffmap_prim(c, mode);             /* points under GL 1.4's attenuation: the program's size */
    if (!gl_validate(c)) return;
    vp = gl_scr.vp;
    /* edge flags where they are drawn: the array's, or the current flag
     * for every vertex (2.8: an array that is off) */
    edges = gl_edges_drawn(c, mode) && (c->arr[GL_ARR_EDGE].on || !c->edge);
    lockable = c->locked && lo >= c->lock_first && hi < c->lock_first + c->lock_count;
    sub = lockable ? c->lock_first : lo;
    n = hi - sub + 1;
    {
        u64 bytes = copy_bytes(c, &vp->info, sub, hi, lockable);
        if (bytes > DRAW_MAX) {
            c->stat.expanded++;
            expand(c, mode, count, itype, idx, first);
            return;
        }
        c->stat.arr++;
        GL_STAT_ADD(c->stat.arr_kv, c->stat.arr_v, n);
        GL_STAT_ADD(c->stat.arr_ki, c->stat.arr_i, count);
    }
    /* the inputs: copies, the locked ones reused, constants */
    for (k = 0; k < vp->info.ninput && nin < 16; k++) {
        struct src *s = &in[nin];
        s32 a = arr_of(vp->info.in[k].sem, vp->info.in[k].sem_index);
        if (vp->info.in[k].hw >= 16) continue;
        memset(s, 0, sizeof *s);
        s->attr = vp->info.in[k].hw;
        s->arr = a;
        nin++;
        if (a < 0 || !c->arr[a].on) {
            s->arr = -1;
            s->k[3] = 1.0f;
            if (a == GL_ARR_COLOR) {
                u32 q;
                for (q = 0; q < 4; q++) s->k[q] = GL_NUB(c->color_ub[q]);
            } else if (a == GL_ARR_NORMAL) {
                memcpy(s->k, c->normal, sizeof c->normal);
            } else if (a == GL_ARR_SCOLOR) {    /* as the immediate layout carries it: in bytes */
                u32 q;
                for (q = 0; q < 4; q++) s->k[q] = GL_NUB(c->scolor_ub[q]);
            } else if (a == GL_ARR_FOG) {
                s->k[0] = c->fogcoord;
            } else if (a >= GL_ARR_TEX0) {
                memcpy(s->k, c->tc[a - GL_ARR_TEX0], sizeof s->k);   /* all four: projected where q is not 1 */
            }
            continue;
        }
        if (lockable && (c->lock_mask & (1u << a))) {
            if (locked_copy(c, a, s)) return;
            continue;
        }
        if ((s->fmt = raw_fmt(a, &c->arr[a], &s->esize)) != 0) {
            s->raw = 1;
            s->stride = c->arr[a].step;
            s->from = c->arr[a].ptr + (u64)sub * c->arr[a].step;
        } else if (convert(c, a, sub, n, s)) {
            return;
        } else {
            GL_STAT_ADD(c->stat.conv_kb, c->stat.conv_b, n * s->esize);
        }
    }
    if (raw_copy(c, in, nin, n)) return;
    /* a kick while the ring gave the copies cleared the marks of the
     * segments they lie in, and started a batch the TIC entries are not
     * marked in: mark both for the batch the draw goes into */
    for (k = 0; k < nin; k++)
        if (in[k].arr >= 0) segs |= 1u << gl_ring_seg(in[k].gpu);
    for (k = 0; k < GL_RING_SEGS; k++)
        if (segs & (1u << k)) gl_ring_use(k);
    gl_tex_touch(c);
    bind(in, nin, n);
    gl_scr.vb_imm = 0;
    p = gl_scr.pb;
    pb_space(p, 8);
    m1(p, NV50_3D_VERTEX_ARRAY_FLUSH, 0);   /* the fetch may hold what it read at these addresses (draw.c) */
    m1(p, NV50_3D_VERTEX_BEGIN_GL, mode);
    if (edges) {
        draw_edges(c, count, itype, idx, first, sub);
    } else if (idx) {
        emit_indices(itype, idx, count, sub);
    } else {
        pb_begin(p, S3D, NV50_3D_VERTEX_BUFFER_FIRST, 2);
        pb_push(p, first - sub);
        pb_push(p, count);
    }
    pb_space(p, 2);
    m1(p, NV50_3D_VERTEX_END_GL, 0);
    gl_draw_done();
}

static int mode_ok(struct gl_context *c, GLenum mode)
{
    if (mode > GL_POLYGON) {
        gl_error(c, GL_INVALID_ENUM);
        return 0;
    }
    return 1;
}

void gli_DrawArrays(struct gl_context *c, GLenum mode, GLint first, GLsizei count)
{
    GL_OUTSIDE(c);
    if (!mode_ok(c, mode)) return;
    if (count < 0 || first < 0) {
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    if (count) draw(c, mode, (u32)count, 0, NULL, (u32)first, 0, 0, 0);
}

static int itype_ok(struct gl_context *c, GLenum type)
{
    if (type != GL_UNSIGNED_BYTE && type != GL_UNSIGNED_SHORT && type != GL_UNSIGNED_INT) {
        gl_error(c, GL_INVALID_ENUM);
        return 0;
    }
    return 1;
}

void gli_DrawElements(struct gl_context *c, GLenum mode, GLsizei count, GLenum type, const GLvoid *indices)
{
    GL_OUTSIDE(c);
    if (!mode_ok(c, mode) || !itype_ok(c, type)) return;
    if (count < 0) {
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    if (count && indices) draw(c, mode, (u32)count, type, indices, 0, 0, 0, 0);
}

/* GL 1.2 2.8: glDrawElements whose indices lie in [start, end]; an index
 * outside is undefined in GL: here its vertex fetches nothing (the arrays'
 * limits) */
void gli_DrawRangeElements(struct gl_context *c, GLenum mode, GLuint start, GLuint end, GLsizei count, GLenum type,
                           const GLvoid *indices)
{
    GL_OUTSIDE(c);
    if (!mode_ok(c, mode) || !itype_ok(c, type)) return;
    if (count < 0 || end < start) {
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    if (count && indices) draw(c, mode, (u32)count, type, indices, 0, 1, start, end);
}

/* glMultiDrawArrays, glMultiDrawElements (GL 1.4 2.8; the EXT names derive
 * from them, glext.in): "the same effect as" glDrawArrays(mode, first[i],
 * count[i]) and glDrawElements(mode, count[i], type, indices[i]) for each
 * i below primcount whose count is above 0, each through draw() as those
 * commands go (locked arrays, selection and feedback as theirs). A negative
 * primcount is GL_INVALID_VALUE (Mesa's _mesa_validate_MultiDraw*); a
 * count of 0 or below draws nothing and is no error (1.4's loop skips it;
 * Mesa's GL 4.5 rule refuses a negative one); a negative first is
 * glDrawArrays' GL_INVALID_VALUE for that range alone, as the loop makes
 * it. Compiled into lists as the draws they make (list.c). */
static int multi_ok(struct gl_context *c, GLenum mode, GLsizei primcount)
{
    if (primcount < 0) {
        gl_error(c, GL_INVALID_VALUE);
        return 0;
    }
    return mode_ok(c, mode);
}

void gli_MultiDrawArrays(struct gl_context *c, GLenum mode, const GLint *first, const GLsizei *count, GLsizei drawcount)
{
    GLsizei i;
    GL_OUTSIDE(c);
    if (!multi_ok(c, mode, drawcount) || !first || !count) return;
    for (i = 0; i < drawcount; i++) {
        if (count[i] <= 0) continue;
        if (first[i] < 0) {
            gl_error(c, GL_INVALID_VALUE);
            continue;
        }
        draw(c, mode, (u32)count[i], 0, NULL, (u32)first[i], 0, 0, 0);
    }
}

void gli_MultiDrawElements(struct gl_context *c, GLenum mode, const GLsizei *count, GLenum type,
                           const GLvoid *const *indices, GLsizei drawcount)
{
    GLsizei i;
    GL_OUTSIDE(c);
    if (!multi_ok(c, mode, drawcount) || !itype_ok(c, type) || !count || !indices) return;
    for (i = 0; i < drawcount; i++)
        if (count[i] > 0 && indices[i]) draw(c, mode, (u32)count[i], type, indices[i], 0, 0, 0, 0);
}
