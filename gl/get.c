/* SPDX-License-Identifier: MIT */
/*
 * get.c - glGetBooleanv/Integerv/Floatv/Doublev for the state gl/ keeps
 * (GL 1.1 6.1.2 for the conversions). Limits come from caps.c (rule 1),
 * the buffer sizes from the drawable. A query gl/ does not answer yet is
 * GL_INVALID_ENUM and one log line (a table-driven glGet of every GL 1.1
 * value is not built: what gate 8.8 needs, docs/design.md "Phases and gates";
 * docs/history/plans/opengl-plan.md 5.4).
 */
#include "gl_int.h"

/* how integer queries convert a value (6.1.2) */
#define K_INT   0                       /* rounded to the nearest integer */
#define K_COLOR 1                       /* [-1, 1] mapped onto the whole integer range */
#define K_ENUM  2                       /* an enum or a mask: exact */

struct val {
    u32 n, kind;
    GLdouble v[16];
};

static void set1(struct val *r, u32 kind, GLdouble a)
{
    r->n = 1;
    r->kind = kind;
    r->v[0] = a;
}

static void set4(struct val *r, u32 kind, GLdouble a, GLdouble b, GLdouble c, GLdouble d)
{
    r->n = 4;
    r->kind = kind;
    r->v[0] = a; r->v[1] = b; r->v[2] = c; r->v[3] = d;
}

static void setm(struct val *r, const struct gl_mat *m)
{
    u32 i;
    r->n = 16;
    r->kind = K_INT;
    for (i = 0; i < 16; i++) r->v[i] = m->m[i];
}

static u32 bits(const struct gl_context *c, GLenum pname)
{
    const struct gl_drawable *dr = c->dr;
    int b565 = dr && dr->d.color == GL_DRV_COLOR_B5G6R5;
    if (!dr) return 0;
    switch (pname) {
    case GL_RED_BITS: case GL_BLUE_BITS: return b565 ? 5 : 8;
    case GL_GREEN_BITS: return b565 ? 6 : 8;
    case GL_ALPHA_BITS: return b565 ? 0 : 8;
    case GL_DEPTH_BITS: return dr->d.depth_bits;
    case GL_STENCIL_BITS: return dr->d.stencil_bits;
    }
    return 0;
}

static int query(struct gl_context *c, GLenum pname, struct val *r)
{
    const struct gl_state *s = &c->st;
    const struct gl_limit *l;
    int cap;
    switch (pname) {
    case GL_VIEWPORT: set4(r, K_INT, s->vp_x, s->vp_y, s->vp_w, s->vp_h); return 1;
    case GL_SCISSOR_BOX: set4(r, K_INT, s->sc_x, s->sc_y, s->sc_w, s->sc_h); return 1;
    case GL_DEPTH_RANGE: set4(r, K_COLOR, s->depth_near, s->depth_far, 0, 0); r->n = 2; return 1;
    case GL_MODELVIEW_MATRIX: setm(r, &c->mv[c->mv_n - 1]); return 1;
    case GL_PROJECTION_MATRIX: setm(r, &c->proj[c->proj_n - 1]); return 1;
    case GL_TEXTURE_MATRIX: setm(r, &c->tex[c->active_unit][c->tex_n[c->active_unit] - 1]); return 1;
    case GL_MATRIX_MODE: set1(r, K_ENUM, c->matrix_mode); return 1;
    case GL_MODELVIEW_STACK_DEPTH: set1(r, K_INT, c->mv_n); return 1;
    case GL_PROJECTION_STACK_DEPTH: set1(r, K_INT, c->proj_n); return 1;
    case GL_TEXTURE_STACK_DEPTH: set1(r, K_INT, c->tex_n[c->active_unit]); return 1;
    case GL_COLOR_CLEAR_VALUE:
        set4(r, K_COLOR, s->clear_color[0], s->clear_color[1], s->clear_color[2], s->clear_color[3]);
        return 1;
    case GL_DEPTH_CLEAR_VALUE: set1(r, K_COLOR, s->clear_depth); return 1;
    case GL_STENCIL_CLEAR_VALUE: set1(r, K_INT, s->clear_stencil); return 1;
    case GL_CURRENT_COLOR: set4(r, K_COLOR, c->color[0], c->color[1], c->color[2], c->color[3]); return 1;
    case GL_CURRENT_TEXTURE_COORDS:     /* the active unit's (GL_ARB_multitexture) */
        set4(r, K_INT, c->tc[c->active_unit][0], c->tc[c->active_unit][1], c->tc[c->active_unit][2],
             c->tc[c->active_unit][3]);
        return 1;
    case GL_CURRENT_NORMAL: set4(r, K_COLOR, c->normal[0], c->normal[1], c->normal[2], 0); r->n = 3; return 1;
    case GL_SHADE_MODEL: set1(r, K_ENUM, s->shade_model); return 1;
    case GL_FRONT_FACE: set1(r, K_ENUM, s->front_face); return 1;
    case GL_CULL_FACE_MODE: set1(r, K_ENUM, s->cull_mode); return 1;
    case GL_POLYGON_MODE: set4(r, K_ENUM, s->poly_front, s->poly_back, 0, 0); r->n = 2; return 1;
    case GL_POLYGON_OFFSET_FACTOR: set1(r, K_INT, s->offset_factor); return 1;
    case GL_POLYGON_OFFSET_UNITS: set1(r, K_INT, s->offset_units); return 1;
    case GL_ALPHA_TEST_FUNC: set1(r, K_ENUM, s->alpha_func); return 1;
    case GL_ALPHA_TEST_REF: set1(r, K_COLOR, s->alpha_ref); return 1;
    case GL_BLEND_SRC: set1(r, K_ENUM, s->blend_src); return 1;
    case GL_BLEND_DST: set1(r, K_ENUM, s->blend_dst); return 1;
    case GL_DEPTH_FUNC: set1(r, K_ENUM, s->depth_func); return 1;
    case GL_DEPTH_WRITEMASK: set1(r, K_ENUM, s->depth_mask); return 1;
    case GL_COLOR_WRITEMASK:
        set4(r, K_ENUM, s->color_mask[0], s->color_mask[1], s->color_mask[2], s->color_mask[3]);
        return 1;
    case GL_STENCIL_FUNC: set1(r, K_ENUM, s->stencil_func); return 1;
    case GL_STENCIL_REF: set1(r, K_INT, s->stencil_ref); return 1;
    case GL_STENCIL_VALUE_MASK: set1(r, K_ENUM, s->stencil_vmask); return 1;
    case GL_STENCIL_WRITEMASK: set1(r, K_ENUM, s->stencil_wmask); return 1;
    case GL_STENCIL_FAIL: set1(r, K_ENUM, s->stencil_fail); return 1;
    case GL_STENCIL_PASS_DEPTH_FAIL: set1(r, K_ENUM, s->stencil_zfail); return 1;
    case GL_STENCIL_PASS_DEPTH_PASS: set1(r, K_ENUM, s->stencil_zpass); return 1;
    case GL_LINE_WIDTH: set1(r, K_INT, s->line_width); return 1;
    case GL_POINT_SIZE: set1(r, K_INT, s->point_size); return 1;
    case GL_PACK_ALIGNMENT: set1(r, K_INT, s->pack_align); return 1;
    case GL_UNPACK_ALIGNMENT: set1(r, K_INT, s->unpack_align); return 1;
    case GL_PACK_ROW_LENGTH: case GL_PACK_SKIP_ROWS: case GL_PACK_SKIP_PIXELS: case GL_PACK_SWAP_BYTES:
    case GL_PACK_LSB_FIRST: case GL_UNPACK_ROW_LENGTH: case GL_UNPACK_SKIP_ROWS: case GL_UNPACK_SKIP_PIXELS:
    case GL_UNPACK_SWAP_BYTES: case GL_UNPACK_LSB_FIRST:
        set1(r, K_INT, 0);              /* only the initial values are accepted (state.c) */
        return 1;
    case GL_DRAW_BUFFER: set1(r, K_ENUM, s->draw_buffer); return 1;
    case GL_READ_BUFFER: set1(r, K_ENUM, s->read_buffer); return 1;
    case GL_PERSPECTIVE_CORRECTION_HINT: set1(r, K_ENUM, s->hint[0]); return 1;
    case GL_POINT_SMOOTH_HINT: set1(r, K_ENUM, s->hint[1]); return 1;
    case GL_LINE_SMOOTH_HINT: set1(r, K_ENUM, s->hint[2]); return 1;
    case GL_POLYGON_SMOOTH_HINT: set1(r, K_ENUM, s->hint[3]); return 1;
    case GL_FOG_HINT: set1(r, K_ENUM, s->hint[4]); return 1;
    case GL_FOG_MODE: set1(r, K_ENUM, s->fog_mode); return 1;
    case GL_FOG_DENSITY: set1(r, K_INT, s->fog_density); return 1;
    case GL_FOG_START: set1(r, K_INT, s->fog_start); return 1;
    case GL_FOG_END: set1(r, K_INT, s->fog_end); return 1;
    case GL_FOG_INDEX: set1(r, K_INT, s->fog_index); return 1;
    case GL_FOG_COLOR: set4(r, K_COLOR, s->fog_color[0], s->fog_color[1], s->fog_color[2], s->fog_color[3]); return 1;
    case GL_LIGHT_MODEL_AMBIENT:
        set4(r, K_COLOR, s->lm_ambient[0], s->lm_ambient[1], s->lm_ambient[2], s->lm_ambient[3]);
        return 1;
    case GL_LIGHT_MODEL_LOCAL_VIEWER: set1(r, K_ENUM, s->lm_local); return 1;
    case GL_LIGHT_MODEL_TWO_SIDE: set1(r, K_ENUM, s->lm_two); return 1;
    case GL_COLOR_MATERIAL_FACE: set1(r, K_ENUM, s->cm_face); return 1;
    case GL_COLOR_MATERIAL_PARAMETER: set1(r, K_ENUM, s->cm_mode); return 1;
    case GL_FOG_DISTANCE_MODE_NV:
        if (!gl_caps_has_ext("GL_NV_fog_distance")) break;
        set1(r, K_ENUM, s->fog_dist);
        return 1;
    case GL_DOUBLEBUFFER: case GL_RGBA_MODE: set1(r, K_ENUM, 1); return 1;
    case GL_TEXTURE_BINDING_2D: set1(r, K_ENUM, c->bound[c->active_unit]->name); return 1;
    case GL_TEXTURE_BINDING_CUBE_MAP_ARB:
        if (!gl_caps_has_ext("GL_ARB_texture_cube_map")) break;
        set1(r, K_ENUM, c->bound_cube[c->active_unit]->name);
        return 1;
    case GL_ACTIVE_TEXTURE_ARB:
    case GL_CLIENT_ACTIVE_TEXTURE_ARB:
        if (!gl_caps_has_ext("GL_ARB_multitexture")) break;
        set1(r, K_ENUM, GL_TEXTURE0_ARB + (pname == GL_ACTIVE_TEXTURE_ARB ? c->active_unit : c->client_unit));
        return 1;
    case GL_VERTEX_ARRAY: case GL_NORMAL_ARRAY: case GL_COLOR_ARRAY: case GL_INDEX_ARRAY:
    case GL_TEXTURE_COORD_ARRAY: case GL_EDGE_FLAG_ARRAY: {
        GLboolean on = GL_FALSE;
        gl_client_enabled(c, pname, &on);
        set1(r, K_ENUM, on);
        return 1;
    }
    case GL_RED_BITS: case GL_GREEN_BITS: case GL_BLUE_BITS: case GL_ALPHA_BITS: case GL_DEPTH_BITS:
    case GL_STENCIL_BITS:
        set1(r, K_INT, bits(c, pname));
        return 1;
    }
    {
        GLint v;
        if (gl_array_query(c, pname, &v)) {     /* table 6.6, the lock */
            set1(r, K_ENUM, (GLdouble)v);
            return 1;
        }
    }
    if ((l = gl_caps_limit(pname)) != NULL) {
        set4(r, K_INT, l->v[0], l->v[1], 0, 0);
        r->n = l->n;
        return 1;
    }
    if ((cap = gl_cap_index(pname)) >= 0) {   /* every enable is a boolean query too */
        set1(r, K_ENUM, gl_on(c, cap));
        return 1;
    }
    return 0;
}

static int get(struct gl_context *c, GLenum pname, struct val *r)
{
    if (c->in_begin) {
        gl_error(c, GL_INVALID_OPERATION);
        return 0;
    }
    if (!query(c, pname, r)) {
        gl_error(c, GL_INVALID_ENUM);
        if (!(c->logged & 0x200u)) {
            c->logged |= 0x200u;
            gl_log("glGet(0x%x) not answered (not implemented, or not reported yet: caps.c)", pname);
        }
        return 0;
    }
    return 1;
}

static GLint to_int(const struct val *r, u32 i)
{
    GLdouble v = r->v[i];
    if (r->kind == K_ENUM) return (GLint)(GLuint)v;
    if (r->kind == K_COLOR) {
        v *= 2147483647.0;
        if (v >= 2147483647.0) return 2147483647;
        if (v <= -2147483648.0) return (GLint)0x80000000u;
    }
    v = v < 0 ? v - 0.5 : v + 0.5;
    if (v >= 2147483647.0) return 2147483647;
    if (v <= -2147483648.0) return (GLint)0x80000000u;
    return (GLint)v;
}

void gli_GetIntegerv(struct gl_context *c, GLenum pname, GLint *out)
{
    struct val r;
    u32 i;
    if (!out || !get(c, pname, &r)) return;
    for (i = 0; i < r.n; i++) out[i] = to_int(&r, i);
}

void gli_GetFloatv(struct gl_context *c, GLenum pname, GLfloat *out)
{
    struct val r;
    u32 i;
    if (!out || !get(c, pname, &r)) return;
    for (i = 0; i < r.n; i++) out[i] = (GLfloat)r.v[i];
}

void gli_GetDoublev(struct gl_context *c, GLenum pname, GLdouble *out)
{
    struct val r;
    u32 i;
    if (!out || !get(c, pname, &r)) return;
    for (i = 0; i < r.n; i++) out[i] = r.v[i];
}

void gli_GetBooleanv(struct gl_context *c, GLenum pname, GLboolean *out)
{
    struct val r;
    u32 i;
    if (!out || !get(c, pname, &r)) return;
    for (i = 0; i < r.n; i++) out[i] = r.v[i] != 0.0 ? GL_TRUE : GL_FALSE;
}
