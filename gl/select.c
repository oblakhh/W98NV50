/* SPDX-License-Identifier: MIT */
/*
 * select.c - selection and feedback (GL 1.1 5.2, 5.3;
 * docs/history/plans/gl11-plan.md WP7): glRenderMode, glSelectBuffer, the name
 * stack, glFeedbackBuffer, glPassThrough, and the draws while the render
 * mode is not GL_RENDER, which never reach the channel.
 *
 * Every draw hands its vertices over (gl_int.h: gl_select_draw from
 * gl_draw_vertices for glBegin/glEnd, gl_select_arrays from the array
 * draws, gl_select_rpos from glRasterPos, gl_select_pixels from glBitmap,
 * glDrawPixels and glCopyPixels). The vertices go through the CPU's
 * pipeline (swtnl.c): the position alone for selection, the whole vertex
 * for feedback. The primitives of the ten types are then assembled as
 * 2.6.1 names them, clipped against the view volume and the clip planes
 * (2.11), and polygons are culled by their facing (3.5.1).
 *
 * Selection (5.2): a point, a line or a polygon of which something is
 * left after clipping, and a valid raster position, is a hit: its window
 * depths (the clipped vertices') widen the pending record's minimum and
 * maximum. A culled polygon is no hit; the polygon mode plays no part.
 * The record (the number of names, the two depths scaled to 2^32 - 1, the
 * names from the bottom of the stack) is written when the name stack
 * changes or glRenderMode is called and a hit is pending. A record that
 * does not fit is written as far as it fits; glRenderMode then returns
 * -1. glBitmap, glDrawPixels and glCopyPixels are no hits (5.2 names the
 * glRasterPos command, not them).
 *
 * Feedback (5.3): what would be rasterised, after clipping, culling and
 * the polygon mode: GL_POINT_TOKEN and a vertex; GL_LINE_TOKEN, or
 * GL_LINE_RESET_TOKEN where the line stipple starts again (the first
 * segment written after glBegin, every segment of GL_LINES, the first
 * edge of a polygon drawn as lines), and two vertices; GL_POLYGON_TOKEN,
 * the count and the clipped polygon's vertices (one polygon a triangle,
 * a quadrilateral or a GL_POLYGON: nothing is split into triangles); under
 * GL_LINE or GL_POINT the polygon's boundary edges or their first
 * vertices (the edge flags, 2.6.2; the edges the clipping adds are
 * boundary edges). A vertex is x, y (GL_2D), z (GL_3D and up), the clip w
 * (GL_4D_COLOR_TEXTURE), the colour (GL_3D_COLOR and up: the lit one, a
 * back-facing polygon's back colour under two-sided lighting, the
 * provoking vertex's under GL_FLAT; the primary colour, 1.2 5.3: under
 * GL_SEPARATE_SPECULAR_COLOR without the specular term, which only the
 * colour sum adds) and unit 0's four texture coordinates
 * after generation and the texture matrix, not divided by q
 * (GL_*_COLOR_TEXTURE). The pixel commands write their token and the
 * raster position with its colour and coordinates. Values past the
 * buffer's end are counted and dropped; glRenderMode then returns -1.
 *
 * As the draw path has them: an immediate vertex's colour is the byte
 * colour of the wide layout (clamped, 8 bits a component).
 */
#include "gl_int.h"

/* ------------------------------------------------------------ the buffers */

static void fb_put(struct gl_context *c, GLfloat v)
{
    struct gl_select *s = &c->sel;
    if (s->fb && s->fb_n < (u32)s->fb_size) s->fb[s->fb_n] = v;
    else s->fb_overflow = 1;
    s->fb_n++;
}

/* a vertex in the buffer's format (table 5.2) */
static void fb_vertex(struct gl_context *c, const GLfloat *win, const GLfloat *color, const GLfloat *tc)
{
    GLenum t = c->sel.fb_type;
    u32 k;
    fb_put(c, win[0]);
    fb_put(c, win[1]);
    if (t == GL_2D) return;
    fb_put(c, win[2]);
    if (t == GL_3D) return;
    if (t == GL_4D_COLOR_TEXTURE) fb_put(c, win[3]);
    for (k = 0; k < 4; k++) fb_put(c, color[k]);
    if (t == GL_3D_COLOR) return;
    for (k = 0; k < 4; k++) fb_put(c, tc[k]);
}

static void sel_put(struct gl_context *c, GLuint v)
{
    struct gl_select *s = &c->sel;
    if (s->sel && s->sel_n < (u32)s->sel_size) s->sel[s->sel_n] = v;
    else s->sel_overflow = 1;
    s->sel_n++;
}

/* a window depth as the record has it: [0, 1] onto [0, 2^32 - 1] */
static GLuint sel_depth(GLfloat z)
{
    double d = (double)z;
    if (!(d > 0.0)) return 0;
    if (d >= 1.0) return 0xffffffffu;
    return (GLuint)(d * 4294967295.0 + 0.5);
}

/* the pending hit's record, if there is one (5.2) */
static void sel_flush(struct gl_context *c)
{
    struct gl_select *s = &c->sel;
    u32 k;
    if (!s->hit) return;
    sel_put(c, s->nnames);
    sel_put(c, sel_depth(s->zmin));
    sel_put(c, sel_depth(s->zmax));
    for (k = 0; k < s->nnames; k++) sel_put(c, s->names[k]);
    s->hits++;
    s->hit = 0;
}

static void sel_hit(struct gl_context *c, GLfloat z)
{
    struct gl_select *s = &c->sel;
    if (!s->hit) {
        s->hit = 1;
        s->zmin = s->zmax = z;
    } else {
        if (z < s->zmin) s->zmin = z;
        if (z > s->zmax) s->zmax = z;
    }
}

/* ------------------------------------------------------------ the entries */

GLint gli_RenderMode(struct gl_context *c, GLenum mode)
{
    struct gl_select *s = &c->sel;
    GLint r = 0;
    if (c->in_begin) {
        gl_error_why(c, GL_INVALID_OPERATION, "between glBegin and glEnd");
        return 0;
    }
    if (mode != GL_RENDER && mode != GL_SELECT && mode != GL_FEEDBACK) {
        gl_error(c, GL_INVALID_ENUM);
        return 0;
    }
    /* 5.2, 5.3: the buffer comes first */
    if (mode == GL_SELECT && !s->sel_size) {
        gl_error_why(c, GL_INVALID_OPERATION, "glRenderMode(GL_SELECT) before glSelectBuffer");
        return 0;
    }
    if (mode == GL_FEEDBACK && !s->fb_size) {
        gl_error_why(c, GL_INVALID_OPERATION, "glRenderMode(GL_FEEDBACK) before glFeedbackBuffer");
        return 0;
    }
    if (c->render_mode == GL_SELECT) {
        sel_flush(c);
        r = s->sel_overflow ? -1 : (GLint)s->hits;
        s->sel_n = 0;
        s->hits = 0;
        s->sel_overflow = 0;
        s->nnames = 0;                  /* the stack is empty outside selection */
    } else if (c->render_mode == GL_FEEDBACK) {
        r = s->fb_overflow ? -1 : (GLint)s->fb_n;
        s->fb_n = 0;
        s->fb_overflow = 0;
    }
    s->hit = 0;
    s->fb_reset = 0;
    c->render_mode = mode;
    return r;
}

void gli_SelectBuffer(struct gl_context *c, GLsizei size, GLuint *buffer)
{
    GL_OUTSIDE(c);
    if (size < 0) {
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    if (c->render_mode == GL_SELECT) {
        gl_error(c, GL_INVALID_OPERATION);
        return;
    }
    c->sel.sel = buffer;
    c->sel.sel_size = buffer ? size : 0;
    c->sel.sel_n = 0;
    c->sel.hits = 0;
    c->sel.sel_overflow = 0;
    c->sel.hit = 0;
}

void gli_FeedbackBuffer(struct gl_context *c, GLsizei size, GLenum type, GLfloat *buffer)
{
    GL_OUTSIDE(c);
    if (c->render_mode == GL_FEEDBACK) {
        gl_error(c, GL_INVALID_OPERATION);
        return;
    }
    if (size < 0) {
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    if (type != GL_2D && type != GL_3D && type != GL_3D_COLOR && type != GL_3D_COLOR_TEXTURE &&
        type != GL_4D_COLOR_TEXTURE) {
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
    c->sel.fb = buffer;
    c->sel.fb_size = buffer ? size : 0;
    c->sel.fb_type = type;
    c->sel.fb_n = 0;
    c->sel.fb_overflow = 0;
}

/* the name stack: ignored outside selection (5.2) */

void gli_InitNames(struct gl_context *c)
{
    GL_OUTSIDE(c);
    if (c->render_mode != GL_SELECT) return;
    sel_flush(c);
    c->sel.nnames = 0;
}

void gli_LoadName(struct gl_context *c, GLuint name)
{
    GL_OUTSIDE(c);
    if (c->render_mode != GL_SELECT) return;
    if (!c->sel.nnames) {
        gl_error_why(c, GL_INVALID_OPERATION, "glLoadName on an empty name stack");
        return;
    }
    sel_flush(c);
    c->sel.names[c->sel.nnames - 1] = name;
}

void gli_PushName(struct gl_context *c, GLuint name)
{
    GL_OUTSIDE(c);
    if (c->render_mode != GL_SELECT) return;
    if (c->sel.nnames >= GL_NAME_DEPTH) {
        gl_error(c, GL_STACK_OVERFLOW);
        return;
    }
    sel_flush(c);
    c->sel.names[c->sel.nnames++] = name;
}

void gli_PopName(struct gl_context *c)
{
    GL_OUTSIDE(c);
    if (c->render_mode != GL_SELECT) return;
    if (!c->sel.nnames) {
        gl_error(c, GL_STACK_UNDERFLOW);
        return;
    }
    sel_flush(c);
    c->sel.nnames--;
}

void gli_PassThrough(struct gl_context *c, GLfloat token)
{
    GL_OUTSIDE(c);
    if (c->render_mode != GL_FEEDBACK) return;
    fb_put(c, (GLfloat)GL_PASS_THROUGH_TOKEN);
    fb_put(c, token);
}

/* ------------------------------------------------------------ primitives */

static void point(struct gl_context *c, const struct gl_tnl_out *v)
{
    if (v->clipmask) return;
    if (c->render_mode == GL_SELECT) {
        sel_hit(c, v->win[2]);
        return;
    }
    fb_put(c, (GLfloat)GL_POINT_TOKEN);
    fb_vertex(c, v->win, v->color[0], v->tc[0]);
}

/* the segment a-b; under GL_FLAT with b's colour (2.13.7) */
static void line(struct gl_context *c, const struct gl_tnl_out *a, const struct gl_tnl_out *b)
{
    struct gl_tnl_out x = *a, y = *b;
    int feedback = c->render_mode == GL_FEEDBACK;
    if (!gl_tnl_clip_line(c, &x, &y, feedback && c->st.shade_model == GL_FLAT ? b : NULL)) return;
    if (!feedback) {
        sel_hit(c, x.win[2]);
        sel_hit(c, y.win[2]);
        return;
    }
    fb_put(c, (GLfloat)(c->sel.fb_reset ? GL_LINE_RESET_TOKEN : GL_LINE_TOKEN));
    c->sel.fb_reset = 0;
    fb_vertex(c, x.win, x.color[0], x.tc[0]);
    fb_vertex(c, y.win, y.color[0], y.tc[0]);
}

/* room for a polygon and what the clipping adds to it */
struct work {
    struct gl_tnl_out *v, *tmp;
    u32 cap;
};

/* the polygon of the n vertices in w->v; flat: its provoking vertex */
static void polygon(struct gl_context *c, struct work *w, u32 n, const struct gl_tnl_out *flat)
{
    const struct gl_state *s = &c->st;
    int feedback = c->render_mode == GL_FEEDBACK, front;
    GLenum mode;
    u32 i, f;
    n = gl_tnl_clip_poly(c, w->v, n, w->tmp, w->cap, feedback && s->shade_model == GL_FLAT ? flat : NULL);
    if (!n) return;
    front = gl_tnl_front(c, w->v, n, NULL);
    if ((s->en >> GLC_CULL_FACE) & 1) {         /* 3.5.1 */
        if (s->cull_mode == GL_FRONT_AND_BACK || (s->cull_mode == GL_FRONT) == (front != 0)) return;
    }
    if (!feedback) {
        for (i = 0; i < n; i++) sel_hit(c, w->v[i].win[2]);
        return;
    }
    f = front ? 0u : 1u;                        /* 2.13.1: a back face has the back colour */
    mode = front ? s->poly_front : s->poly_back;
    if (mode == GL_FILL) {
        fb_put(c, (GLfloat)GL_POLYGON_TOKEN);
        fb_put(c, (GLfloat)n);
        for (i = 0; i < n; i++) fb_vertex(c, w->v[i].win, w->v[i].color[f], w->v[i].tc[0]);
    } else if (mode == GL_LINE) {
        c->sel.fb_reset = 1;
        for (i = 0; i < n; i++) {
            const struct gl_tnl_out *a = &w->v[i], *b = &w->v[i + 1 < n ? i + 1 : 0];
            if (!a->edge) continue;
            fb_put(c, (GLfloat)(c->sel.fb_reset ? GL_LINE_RESET_TOKEN : GL_LINE_TOKEN));
            c->sel.fb_reset = 0;
            fb_vertex(c, a->win, a->color[f], a->tc[0]);
            fb_vertex(c, b->win, b->color[f], b->tc[0]);
        }
    } else {
        for (i = 0; i < n; i++) {
            if (!w->v[i].edge) continue;
            fb_put(c, (GLfloat)GL_POINT_TOKEN);
            fb_vertex(c, w->v[i].win, w->v[i].color[f], w->v[i].tc[0]);
        }
    }
}

/* the vertices i0.. of v as a polygon; `edges`: their edge flags count
 * (independent triangles, quadrilaterals and polygons, 2.6.2), else every
 * edge is a boundary edge */
static void poly3(struct gl_context *c, struct work *w, const struct gl_tnl_out *v, u32 i0, u32 i1, u32 i2,
                  const struct gl_tnl_out *flat, int edges)
{
    w->v[0] = v[i0];
    w->v[1] = v[i1];
    w->v[2] = v[i2];
    if (!edges) w->v[0].edge = w->v[1].edge = w->v[2].edge = 1;
    polygon(c, w, 3, flat);
}

static void poly4(struct gl_context *c, struct work *w, const struct gl_tnl_out *v, u32 i0, u32 i1, u32 i2, u32 i3,
                  const struct gl_tnl_out *flat, int edges)
{
    w->v[0] = v[i0];
    w->v[1] = v[i1];
    w->v[2] = v[i2];
    w->v[3] = v[i3];
    if (!edges) w->v[0].edge = w->v[1].edge = w->v[2].edge = w->v[3].edge = 1;
    polygon(c, w, 4, flat);
}

#define SMALL_CAP (4 + GL_TNL_CLIP_PLANES)

/* the primitives of n transformed vertices (n whole: gl_whole), 2.6.1;
 * the provoking vertices of table 2.9 */
static void primitives(struct gl_context *c, GLenum prim, const struct gl_tnl_out *v, u32 n)
{
    struct gl_tnl_out small[2 * SMALL_CAP];     /* not initialised: polygon() fills what it reads */
    struct work w;
    u32 i;
    w.v = small;
    w.tmp = small + SMALL_CAP;
    w.cap = SMALL_CAP;
    c->sel.fb_reset = 1;                        /* 3.4.2: glBegin starts the stipple again */
    switch (prim) {
    case GL_POINTS:
        for (i = 0; i < n; i++) point(c, &v[i]);
        break;
    case GL_LINES:
        for (i = 0; i + 1 < n; i += 2) {
            c->sel.fb_reset = 1;                /* ... and so does every independent segment */
            line(c, &v[i], &v[i + 1]);
        }
        break;
    case GL_LINE_STRIP:
    case GL_LINE_LOOP:
        for (i = 0; i + 1 < n; i++) line(c, &v[i], &v[i + 1]);
        if (prim == GL_LINE_LOOP && n > 2) line(c, &v[n - 1], &v[0]);
        break;
    case GL_TRIANGLES:
        for (i = 0; i + 2 < n; i += 3) poly3(c, &w, v, i, i + 1, i + 2, &v[i + 2], 1);
        break;
    case GL_TRIANGLE_STRIP:
        for (i = 0; i + 2 < n; i++) {
            if (i & 1) poly3(c, &w, v, i + 1, i, i + 2, &v[i + 2], 0);
            else poly3(c, &w, v, i, i + 1, i + 2, &v[i + 2], 0);
        }
        break;
    case GL_TRIANGLE_FAN:
        for (i = 0; i + 2 < n; i++) poly3(c, &w, v, 0, i + 1, i + 2, &v[i + 2], 0);
        break;
    case GL_QUADS:
        for (i = 0; i + 3 < n; i += 4) poly4(c, &w, v, i, i + 1, i + 2, i + 3, &v[i + 3], 1);
        break;
    case GL_QUAD_STRIP:
        for (i = 0; i + 3 < n; i += 2) poly4(c, &w, v, i, i + 1, i + 3, i + 2, &v[i + 3], 0);
        break;
    case GL_POLYGON:
        if (n <= 4) {
            memcpy(w.v, v, n * sizeof *v);
            polygon(c, &w, n, &v[0]);
        } else {
            struct work big;
            big.cap = n + GL_TNL_CLIP_PLANES;
            if (!(big.v = (struct gl_tnl_out *)gl_alloc(2 * big.cap * (u32)sizeof *v))) {
                gl_error(c, GL_OUT_OF_MEMORY);
                break;
            }
            big.tmp = big.v + big.cap;
            memcpy(big.v, v, n * sizeof *v);
            polygon(c, &big, n, &v[0]);
            gl_free(big.v);
        }
        break;
    }
}

/* ------------------------------------------------------------ hooks (gl_int.h) */

void gl_select_draw(struct gl_context *c, GLenum prim, const void *v, u32 n, u32 layout)
{
    const u8 *p = (const u8 *)v, *edge = c->imm_edge ? c->ebuf : NULL;  /* imm.c's flags of this primitive */
    u32 stride = layout ? GL_VTXW_BYTES : GL_VTX_BYTES, i;              /* whole wide vertices (gl_int.h) */
    struct gl_tnl_out *o;
    if (!n) return;
    if (!(o = (struct gl_tnl_out *)gl_alloc(n * (u32)sizeof *o))) {
        gl_error(c, GL_OUT_OF_MEMORY);
        return;
    }
    for (i = 0; i < n; i++, p += stride) {
        if (c->render_mode == GL_SELECT) {
            gl_tnl_position(c, (const GLfloat *)p, &o[i]);     /* both layouts begin with the position */
        } else {
            struct gl_tnl_in in;
            gl_tnl_in_imm(c, p, layout, &in);
            gl_tnl_vertex(c, &in, &o[i]);
        }
        o[i].edge = (u8)(edge ? edge[i] != 0 : 1);
    }
    primitives(c, prim, o, n);
    gl_free(o);
}

void gl_select_arrays(struct gl_context *c, GLenum mode, u32 count, GLenum itype, const void *idx, u32 first)
{
    struct gl_tnl_out *o;
    u32 i;
    if (!c->arr[GL_ARR_VERTEX].on) return;      /* 2.8: no vertex array, no primitives */
    if (!(count = gl_whole(mode, count))) return;
    /* every vertex transformed once, in one piece; a count whose size would not fit is no memory either */
    if (count > 0xffffffffu / (u32)sizeof *o || !(o = (struct gl_tnl_out *)gl_alloc(count * (u32)sizeof *o))) {
        gl_error(c, GL_OUT_OF_MEMORY);
        return;
    }
    for (i = 0; i < count; i++) {
        struct gl_arr_elem e;
        u32 k = first + i;
        if (idx) {
            if (itype == GL_UNSIGNED_BYTE) k = ((const GLubyte *)idx)[i];
            else if (itype == GL_UNSIGNED_SHORT) k = ((const GLushort *)idx)[i];
            else k = ((const GLuint *)idx)[i];
        }
        gl_arr_element(c, k, &e);
        if (c->render_mode == GL_SELECT) {
            gl_tnl_position(c, e.pos, &o[i]);
        } else {
            struct gl_tnl_in in;
            gl_tnl_in_elem(c, &e, &in);
            gl_tnl_vertex(c, &in, &o[i]);
        }
        o[i].edge = (u8)((e.has & (1u << GL_ARR_EDGE)) ? e.edge != 0 : c->edge != 0);
    }
    primitives(c, mode, o, count);
    gl_free(o);
}

void gl_select_rpos(struct gl_context *c)
{
    if (c->render_mode == GL_SELECT && c->rpos.valid) sel_hit(c, c->rpos.win[2]);
}

void gl_select_pixels(struct gl_context *c, GLenum token)
{
    const struct gl_rpos *r = &c->rpos;
    if (c->render_mode != GL_FEEDBACK || !r->valid) return;
    fb_put(c, (GLfloat)token);
    fb_vertex(c, r->win, r->color, r->tc[0]);
}

GLvoid *gl_select_pointer(struct gl_context *c, GLenum pname)
{
    return pname == GL_SELECTION_BUFFER_POINTER ? (GLvoid *)c->sel.sel : (GLvoid *)c->sel.fb;
}

int gl_select_get(struct gl_context *c, GLenum pname, struct gl_val *r)
{
    switch (pname) {
    case GL_RENDER_MODE: gl_set1(r, GL_K_ENUM, c->render_mode); return 1;
    case GL_NAME_STACK_DEPTH: gl_set1(r, GL_K_INT, c->sel.nnames); return 1;
    case GL_SELECTION_BUFFER_SIZE: gl_set1(r, GL_K_INT, c->sel.sel_size); return 1;
    case GL_FEEDBACK_BUFFER_SIZE: gl_set1(r, GL_K_INT, c->sel.fb_size); return 1;
    case GL_FEEDBACK_BUFFER_TYPE: gl_set1(r, GL_K_ENUM, c->sel.fb_type); return 1;
    }
    return 0;
}
