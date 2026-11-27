/* SPDX-License-Identifier: MIT */
/*
 * imm.c - immediate mode (GL 1.1 2.6-2.7; docs/history/plans/opengl-plan.md
 * 4.5): glBegin/glEnd, the current colour, texture coordinates and normal, the
 * vertices of a primitive assembled into the fixed layout (gl_int.h
 * struct gl_vtx) and drawn at glEnd (draw.c).
 *
 * The other Vertex/Color/TexCoord/Normal/Rect forms are generated
 * conversions to the entries here (tools/gen/gldispatch.py derive()), and
 * so are the MultiTexCoord*ARB forms of GL_ARB_multitexture (glext.in):
 * the layout carries the coordinates of both texture units.
 *
 * G21: a primitive whose vertex program reads more than the compact
 * layout has (ffmap.c gl_ffmap_needs: the normal for lighting or a
 * generation that reads it; a unit's r and q for a generation or its
 * texture matrix) is assembled in the wide layout (gl_int.h struct
 * gl_vtxw: the current normal and all four coordinates of each unit),
 * decided at glBegin from the state, which cannot change before glEnd; a
 * q other than 1 takes a primitive into it at its vertex, and the draw
 * divides those units' coordinates by q per fragment (gl_ffmap_src).
 *
 * GL 1.4's secondary colour and fog coordinate (2.7; docs/plans/gl14-plan.md
 * WP5, D6): current values like the colour, allowed between glBegin and
 * glEnd, carried by the wide layout only (gl_vtxw.scol, .fog): a program
 * that reads either (gl_ffmap_needs: GL_COLOR_SUM without lighting, fog
 * from the fog coordinate) takes the wide layout at glBegin.
 */
#include "gl_int.h"

/* the most vertices of the layout `wide` one primitive may have */
static u32 vmax(int wide)
{
    return wide ? GL_VTXW_MAX : GL_VTX_MAX;
}

/* vbuf holds room for vcap vertices of the wide layout, whichever one the
 * primitive takes. Beyond the layout's most (vmax: one ring segment) a
 * vertex is refused, logged once, also where vbuf has room for it: vcap
 * may have grown under the compact layout, whose most is twice the wide
 * one's (a wide primitive beyond GL_VTXW_MAX would not fit the ring at its
 * draw and lose every vertex, not only the rest) */
int gl_vbuf_reserve(struct gl_context *c, u32 n)
{
    u32 cap = c->vcap, max = vmax(c->imm_wide);
    void *v;
    if (n > max) {
        if (!(c->logged & GL_LOG_BIG)) {
            c->logged |= GL_LOG_BIG;
            gl_log("a primitive of more than %u vertices: the rest is dropped", max);
        }
        return 1;
    }
    if (n <= c->vcap) return 0;
    while (cap < n && cap < max) cap *= 2;
    if (cap > max) cap = max;
    if (!(v = gl_alloc(cap * GL_VTXW_BYTES))) return 1;
    memcpy(v, c->vbuf, c->nv * (c->imm_wide ? GL_VTXW_BYTES : GL_VTX_BYTES));
    gl_free(c->vbuf);
    c->vbuf = v;
    c->vcap = cap;
    return 0;
}

/* the primitive so far from the compact layout into the wide one: the
 * vertices are rewritten in place from the last (vbuf has room for the
 * wide); their normal, secondary colour and fog coordinate are the
 * current ones (the program did not read them: it would have taken the
 * wide layout at glBegin) and their r and q are 0 and 1 (the compact
 * layout only had q = 1) */
static void imm_widen(struct gl_context *c)
{
    u32 i = c->nv, u;
    if (c->nv > GL_VTXW_MAX) c->nv = i = GL_VTXW_MAX;
    while (i-- > 0) {
        struct gl_vtx v = ((struct gl_vtx *)c->vbuf)[i];
        struct gl_vtxw *w = (struct gl_vtxw *)c->vbuf + i;
        memcpy(w->pos, v.pos, sizeof w->pos);
        memcpy(w->col, v.col, sizeof w->col);
        memcpy(w->nrm, c->normal, sizeof w->nrm);
        memcpy(w->scol, c->scolor_ub, 4);
        w->fog = c->fogcoord;
        for (u = 0; u < GL_TEX_UNITS; u++) {
            w->tc[u][0] = u ? v.tc1[0] : v.tc0[0];
            w->tc[u][1] = u ? v.tc1[1] : v.tc0[1];
            w->tc[u][2] = 0.0f;
            w->tc[u][3] = 1.0f;
        }
    }
    c->imm_wide = 1;
}

/* 2.6.2: the flag of vertex nv. The primitive keeps a byte a vertex only
 * from its first vertex whose flag is FALSE on (the vertices before it
 * TRUE); without room the flags are dropped, and the primitive is drawn
 * as if every flag were TRUE */
static void edge_vertex(struct gl_context *c)
{
    if (c->ecap < c->vcap) {
        u8 *e = (u8 *)gl_alloc(c->vcap);
        if (!e) {
            c->imm_edge = 0;
            return;
        }
        if (c->imm_edge) memcpy(e, c->ebuf, c->nv);
        gl_free(c->ebuf);
        c->ebuf = e;
        c->ecap = c->vcap;
    }
    if (!c->imm_edge) {
        memset(c->ebuf, 1, c->nv);
        c->imm_edge = 1;
    }
    c->ebuf[c->nv] = c->edge ? 1 : 0;
}

static __inline void vertex(struct gl_context *c, GLfloat x, GLfloat y, GLfloat z, GLfloat w)
{
    if (!c->in_begin) return;           /* outside glBegin/glEnd: undefined (2.6.3), ignored */
    if (c->tc_qmask && !c->imm_wide) imm_widen(c);
    if ((c->nv >= c->vcap || c->nv >= vmax(c->imm_wide)) && gl_vbuf_reserve(c, c->nv + 1)) return;
    if (!c->edge || c->imm_edge) edge_vertex(c);
    if (c->imm_wide) {
        struct gl_vtxw *v = (struct gl_vtxw *)c->vbuf + c->nv++;
        u32 u;
        v->pos[0] = x;
        v->pos[1] = y;
        v->pos[2] = z;
        v->pos[3] = w;
        memcpy(v->col, c->color_ub, 4);
        memcpy(v->nrm, c->normal, sizeof v->nrm);
        for (u = 0; u < GL_TEX_UNITS; u++) memcpy(v->tc[u], c->tc[u], sizeof v->tc[u]);
        memcpy(v->scol, c->scolor_ub, 4);
        v->fog = c->fogcoord;
        c->imm_q |= c->tc_qmask;
    } else {
        struct gl_vtx *v = (struct gl_vtx *)c->vbuf + c->nv++;
        v->pos[0] = x;
        v->pos[1] = y;
        v->pos[2] = z;
        v->pos[3] = w;
        memcpy(v->col, c->color_ub, 4);
        v->tc0[0] = c->tcv[0][0];
        v->tc0[1] = c->tcv[0][1];
        v->tc1[0] = c->tcv[1][0];
        v->tc1[1] = c->tcv[1][1];
    }
}

void gli_Vertex2f(struct gl_context *c, GLfloat x, GLfloat y) { vertex(c, x, y, 0.0f, 1.0f); }
void gli_Vertex2fv(struct gl_context *c, const GLfloat *v) { vertex(c, v[0], v[1], 0.0f, 1.0f); }
void gli_Vertex3f(struct gl_context *c, GLfloat x, GLfloat y, GLfloat z) { vertex(c, x, y, z, 1.0f); }
void gli_Vertex3fv(struct gl_context *c, const GLfloat *v) { vertex(c, v[0], v[1], v[2], 1.0f); }

/* The position's w goes to the vertex program as it is (GL 1.1 2.10;
 * shader/frontend/keys.h ffvs_key.gl_pos_w) */
void gli_Vertex4f(struct gl_context *c, GLfloat x, GLfloat y, GLfloat z, GLfloat w)
{
    vertex(c, x, y, z, w);
}

void gli_Color4f(struct gl_context *c, GLfloat r, GLfloat g, GLfloat b, GLfloat a)
{
    c->color[0] = r;
    c->color[1] = g;
    c->color[2] = b;
    c->color[3] = a;
    c->color_ub[0] = gl_ubyte(r);
    c->color_ub[1] = gl_ubyte(g);
    c->color_ub[2] = gl_ubyte(b);
    c->color_ub[3] = gl_ubyte(a);
}

void gli_Color4ub(struct gl_context *c, GLubyte r, GLubyte g, GLubyte b, GLubyte a)
{
    c->color[0] = GL_NUB(r);
    c->color[1] = GL_NUB(g);
    c->color[2] = GL_NUB(b);
    c->color[3] = GL_NUB(a);
    c->color_ub[0] = r;
    c->color_ub[1] = g;
    c->color_ub[2] = b;
    c->color_ub[3] = a;
}

/* The compact layout carries s and t (2D textures); a q other than 1
 * takes the primitive into the wide layout from that vertex on (imm_widen),
 * where all four go to the vertex program and the fragments are divided
 * by q (ffmap.c, G21: projective texturing as 2.10.2 and 3.8 say, also
 * where q differs between a primitive's vertices). */
void gl_set_texcoord(struct gl_context *c, u32 u, GLfloat s, GLfloat t, GLfloat r, GLfloat q)
{
    c->tc[u][0] = s;
    c->tc[u][1] = t;
    c->tc[u][2] = r;
    c->tc[u][3] = q;
    c->tcv[u][0] = s;
    c->tcv[u][1] = t;
    if (q != 1.0f) c->tc_qmask |= (u8)(1u << u);
    else c->tc_qmask &= (u8)~(1u << u);
}

/* ARB_multitexture: glTexCoord is unit 0's */
void gli_TexCoord4f(struct gl_context *c, GLfloat s, GLfloat t, GLfloat r, GLfloat q)
{
    gl_set_texcoord(c, 0, s, t, r, q);
}

/* The target is GL_TEXTUREi_ARB; a unit's number (0, 1) is taken as its
 * enum, logged once a context: Quake III's immediate path (r_primitives 3,
 * code/renderer/tr_shade.c R_ArrayElementDiscrete) passes 0 and 1, and
 * GL_INVALID_ENUM left both units' coordinates stale (multitextured
 * surfaces dark or wrongly textured, docs/compat.md). Mesa's immediate
 * mode takes any target's low three bits without an error
 * (vbo_attrib_tmp.h); gl/ only the unit numbers it has. */
void gli_MultiTexCoord4fARB(struct gl_context *c, GLenum target, GLfloat s, GLfloat t, GLfloat r, GLfloat q)
{
    if (target < GL_TEX_UNITS) {
        if (!(c->logged & GL_LOG_UNITNUM)) {
            c->logged |= GL_LOG_UNITNUM;
            gl_log("glMultiTexCoordARB with target %u: taken as GL_TEXTURE%u_ARB (Quake III's r_primitives 3)", target,
                   target);
        }
        target += GL_TEXTURE0_ARB;
    }
    if (target < GL_TEXTURE0_ARB || target >= GL_TEXTURE0_ARB + GL_TEX_UNITS) {
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
    gl_set_texcoord(c, target - GL_TEXTURE0_ARB, s, t, r, q);
}

void gli_Normal3f(struct gl_context *c, GLfloat x, GLfloat y, GLfloat z)
{
    c->normal[0] = x;                   /* the wide layout's, a constant where an array draw has none (G21) */
    c->normal[1] = y;
    c->normal[2] = z;
}

/* glSecondaryColor3f, glFogCoordf (GL 1.4 2.7; the other 15 secondary
 * colour forms and 3 fog coordinate forms, core and EXT, derive from them
 * with table 2.6's conversions, glext.in): the current values, kept as
 * given (not clamped: 2.7), between glBegin and glEnd too. The secondary
 * colour's alpha is 1, as its initial value's (table 6.5) and Mesa's
 * (vbo_attrib_tmp.h ATTR3F); 2.7's "Secondary A is always set to 0.0"
 * contradicts the table, and 3.9 never reads it. Compiled into lists as
 * themselves (gl_list.in fixed). */
void gli_SecondaryColor3f(struct gl_context *c, GLfloat red, GLfloat green, GLfloat blue)
{
    c->scolor[0] = red;
    c->scolor[1] = green;
    c->scolor[2] = blue;
    c->scolor[3] = 1.0f;
    c->scolor_ub[0] = gl_ubyte(red);    /* clamped and in bytes, what the wide layout takes */
    c->scolor_ub[1] = gl_ubyte(green);
    c->scolor_ub[2] = gl_ubyte(blue);
    c->scolor_ub[3] = 255;
}

void gli_FogCoordf(struct gl_context *c, GLfloat coord)
{
    c->fogcoord = coord;
}

void gli_Begin(struct gl_context *c, GLenum mode)
{
    if (c->in_begin) {
        gl_error(c, GL_INVALID_OPERATION);
        return;
    }
    if (mode > GL_POLYGON) {
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
    c->in_begin = 1;
    c->prim = mode;
    c->nv = 0;
    /* selection and feedback take every attribute (select.c) */
    c->imm_wide = gl_ffmap_needs(c) != 0 || c->tc_qmask || c->render_mode != GL_RENDER;
    c->imm_q = 0;
    c->imm_edge = 0;
}

/* the vertices of whole primitives (2.6.1: an incomplete one is ignored) */
u32 gl_whole(GLenum prim, u32 n)
{
    switch (prim) {
    case GL_POINTS: return n;
    case GL_LINES: return n & ~1u;
    case GL_LINE_STRIP: case GL_LINE_LOOP: return n < 2 ? 0 : n;
    case GL_TRIANGLES: return n - n % 3;
    case GL_TRIANGLE_STRIP: case GL_TRIANGLE_FAN: case GL_POLYGON: return n < 3 ? 0 : n;
    case GL_QUADS: return n & ~3u;
    case GL_QUAD_STRIP: return n < 4 ? 0 : n & ~1u;
    }
    return 0;
}

void gli_End(struct gl_context *c)
{
    u32 n;
    if (!c->in_begin) {
        gl_error(c, GL_INVALID_OPERATION);
        return;
    }
    c->in_begin = 0;
    n = gl_whole(c->prim, c->nv);
    c->nv = 0;
    if (!n) return;
    gl_ffmap_src(c, c->imm_wide ? c->imm_q : 0u);    /* the units whose q was not 1: projected */
    gl_draw_vertices_ef(c, c->prim, c->vbuf, n, c->imm_wide,
                        c->imm_edge && gl_edges_drawn(c, c->prim) ? c->ebuf : NULL);
}

/* 2.9: glRect is a polygon (x1, y1), (x2, y1), (x2, y2), (x1, y2) at z = 0 */
void gli_Rectf(struct gl_context *c, GLfloat x1, GLfloat y1, GLfloat x2, GLfloat y2)
{
    GL_OUTSIDE(c);
    gli_Begin(c, GL_POLYGON);
    vertex(c, x1, y1, 0.0f, 1.0f);
    vertex(c, x2, y1, 0.0f, 1.0f);
    vertex(c, x2, y2, 0.0f, 1.0f);
    vertex(c, x1, y2, 0.0f, 1.0f);
    gli_End(c);
}
