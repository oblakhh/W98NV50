/* SPDX-License-Identifier: MIT */
/*
 * get.c - glGetBooleanv/Integerv/Floatv/Doublev (GL 1.1 6.1.2 for the
 * conversions). Limits come from caps.c (rule 1), the buffer sizes from
 * the drawable, the state of the GL 1.1 completion's files from their
 * getters (gl_int.h gl_list_get ...), every enable from gl_cap_index. A
 * name nothing answers is GL_INVALID_ENUM and one log line.
 *
 * gl/tests/gettab.h lists every glGet and glIsEnabled name of GL 1.1's
 * state tables (6.5-6.21), then GL 1.2's, 1.3's and 1.4's (each row with
 * its version and, for 1.4's, the extension row that also brings it),
 * with its count, conversion and initial value;
 * test_gl_get.c and the scene basic/get-all walk it
 * (docs/history/plans/gl11-plan.md WP9).
 */
#include "gl_int.h"

static void setm(struct gl_val *r, const struct gl_mat *m)
{
    u32 i;
    r->n = 16;
    r->kind = GL_K_INT;
    for (i = 0; i < 16; i++) r->v[i] = m->m[i];
}

/* GL 1.3 6.1.2: a matrix queried transposed, row by row */
static void setmt(struct gl_val *r, const struct gl_mat *m)
{
    u32 i, j;
    r->n = 16;
    r->kind = GL_K_INT;
    for (i = 0; i < 4; i++)
        for (j = 0; j < 4; j++) r->v[i * 4 + j] = m->m[j * 4 + i];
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

static int query(struct gl_context *c, GLenum pname, struct gl_val *r)
{
    const struct gl_state *s = &c->st;
    const struct gl_limit *l;
    int cap;
    switch (pname) {
    case GL_VIEWPORT: gl_set4(r, GL_K_INT, s->vp_x, s->vp_y, s->vp_w, s->vp_h); return 1;
    case GL_SCISSOR_BOX: gl_set4(r, GL_K_INT, s->sc_x, s->sc_y, s->sc_w, s->sc_h); return 1;
    case GL_DEPTH_RANGE: gl_set4(r, GL_K_COLOR, s->depth_near, s->depth_far, 0, 0); r->n = 2; return 1;
    case GL_MODELVIEW_MATRIX: setm(r, &c->mv[c->mv_n - 1]); return 1;
    case GL_PROJECTION_MATRIX: setm(r, &c->proj[c->proj_n - 1]); return 1;
    case GL_TEXTURE_MATRIX: setm(r, &c->tex[c->active_unit][c->tex_n[c->active_unit] - 1]); return 1;
    case GL_MATRIX_MODE: gl_set1(r, GL_K_ENUM, c->matrix_mode); return 1;
    case GL_MODELVIEW_STACK_DEPTH: gl_set1(r, GL_K_INT, c->mv_n); return 1;
    case GL_PROJECTION_STACK_DEPTH: gl_set1(r, GL_K_INT, c->proj_n); return 1;
    case GL_TEXTURE_STACK_DEPTH: gl_set1(r, GL_K_INT, c->tex_n[c->active_unit]); return 1;
    case GL_COLOR_CLEAR_VALUE:
        gl_set4(r, GL_K_COLOR, s->clear_color[0], s->clear_color[1], s->clear_color[2], s->clear_color[3]);
        return 1;
    case GL_DEPTH_CLEAR_VALUE: gl_set1(r, GL_K_COLOR, s->clear_depth); return 1;
    case GL_STENCIL_CLEAR_VALUE: gl_set1(r, GL_K_INT, s->clear_stencil); return 1;
    case GL_CURRENT_COLOR: gl_set4(r, GL_K_COLOR, c->color[0], c->color[1], c->color[2], c->color[3]); return 1;
    case GL_CURRENT_TEXTURE_COORDS:     /* the active unit's (GL_ARB_multitexture) */
        gl_set4(r, GL_K_INT, c->tc[c->active_unit][0], c->tc[c->active_unit][1], c->tc[c->active_unit][2],
                c->tc[c->active_unit][3]);
        return 1;
    case GL_CURRENT_NORMAL: gl_set4(r, GL_K_COLOR, c->normal[0], c->normal[1], c->normal[2], 0); r->n = 3; return 1;
    /* GL 1.4's current values (2.7, table 6.5) while their features are in force */
    case GL_CURRENT_SECONDARY_COLOR:
        if (!gl_has_scolor()) break;
        gl_set4(r, GL_K_COLOR, c->scolor[0], c->scolor[1], c->scolor[2], c->scolor[3]);
        return 1;
    case GL_CURRENT_FOG_COORDINATE:
        if (!gl_has_fogcoord()) break;
        gl_set1(r, GL_K_INT, c->fogcoord);
        return 1;
    case GL_SHADE_MODEL: gl_set1(r, GL_K_ENUM, s->shade_model); return 1;
    case GL_FRONT_FACE: gl_set1(r, GL_K_ENUM, s->front_face); return 1;
    case GL_CULL_FACE_MODE: gl_set1(r, GL_K_ENUM, s->cull_mode); return 1;
    case GL_POLYGON_MODE: gl_set4(r, GL_K_ENUM, s->poly_front, s->poly_back, 0, 0); r->n = 2; return 1;
    case GL_POLYGON_OFFSET_FACTOR: gl_set1(r, GL_K_INT, s->offset_factor); return 1;
    case GL_POLYGON_OFFSET_UNITS: gl_set1(r, GL_K_INT, s->offset_units); return 1;
    case GL_ALPHA_TEST_FUNC: gl_set1(r, GL_K_ENUM, s->alpha_func); return 1;
    case GL_ALPHA_TEST_REF: gl_set1(r, GL_K_COLOR, s->alpha_ref); return 1;
    case GL_BLEND_SRC: gl_set1(r, GL_K_ENUM, s->blend_src); return 1;
    case GL_BLEND_DST: gl_set1(r, GL_K_ENUM, s->blend_dst); return 1;
    /* GL 1.4's blending (4.1.7, table 6.18) while its feature is in force:
     * the constant colour, the equation (either equation row), the factor
     * pairs apart (GL_BLEND_SRC and _DST are the colour pair) */
    case GL_BLEND_COLOR:
        if (!gl_has_blend_color()) break;
        gl_set4(r, GL_K_COLOR, s->blend_color[0], s->blend_color[1], s->blend_color[2], s->blend_color[3]);
        return 1;
    case GL_BLEND_EQUATION:
        if (!gl_has_blend_minmax() && !gl_has_blend_subtract()) break;
        gl_set1(r, GL_K_ENUM, s->blend_eq);
        return 1;
    case GL_BLEND_SRC_RGB: case GL_BLEND_DST_RGB: case GL_BLEND_SRC_ALPHA: case GL_BLEND_DST_ALPHA:
        if (!gl_has_blend_fsep()) break;
        gl_set1(r, GL_K_ENUM, pname == GL_BLEND_SRC_RGB ? s->blend_src : pname == GL_BLEND_DST_RGB ? s->blend_dst :
                              pname == GL_BLEND_SRC_ALPHA ? s->blend_src_a : s->blend_dst_a);
        return 1;
    case GL_DEPTH_FUNC: gl_set1(r, GL_K_ENUM, s->depth_func); return 1;
    case GL_DEPTH_WRITEMASK: gl_set1(r, GL_K_ENUM, s->depth_mask); return 1;
    case GL_COLOR_WRITEMASK:
        gl_set4(r, GL_K_ENUM, s->color_mask[0], s->color_mask[1], s->color_mask[2], s->color_mask[3]);
        return 1;
    case GL_STENCIL_FUNC: gl_set1(r, GL_K_ENUM, s->stencil_func); return 1;
    case GL_STENCIL_REF: gl_set1(r, GL_K_INT, s->stencil_ref); return 1;
    case GL_STENCIL_VALUE_MASK: gl_set1(r, GL_K_ENUM, s->stencil_vmask); return 1;
    case GL_STENCIL_WRITEMASK: gl_set1(r, GL_K_ENUM, s->stencil_wmask); return 1;
    case GL_STENCIL_FAIL: gl_set1(r, GL_K_ENUM, s->stencil_fail); return 1;
    case GL_STENCIL_PASS_DEPTH_FAIL: gl_set1(r, GL_K_ENUM, s->stencil_zfail); return 1;
    case GL_STENCIL_PASS_DEPTH_PASS: gl_set1(r, GL_K_ENUM, s->stencil_zpass); return 1;
    case GL_LINE_WIDTH: gl_set1(r, GL_K_INT, s->line_width); return 1;
    case GL_POINT_SIZE: gl_set1(r, GL_K_INT, s->point_size); return 1;
    /* GL 1.4's point parameters (3.3, table 6.12) while they are in force */
    case GL_POINT_SIZE_MIN: case GL_POINT_SIZE_MAX: case GL_POINT_FADE_THRESHOLD_SIZE:
        if (!gl_has_point_param()) break;
        gl_set1(r, GL_K_INT, pname == GL_POINT_SIZE_MIN ? s->point_min : pname == GL_POINT_SIZE_MAX ? s->point_max :
                              s->point_fade);
        return 1;
    case GL_POINT_DISTANCE_ATTENUATION:
        if (!gl_has_point_param()) break;
        gl_set4(r, GL_K_INT, s->point_atten[0], s->point_atten[1], s->point_atten[2], 0);
        r->n = 3;
        return 1;
    case GL_PACK_ALIGNMENT: gl_set1(r, GL_K_INT, c->pack.alignment); return 1;
    case GL_PACK_ROW_LENGTH: gl_set1(r, GL_K_INT, c->pack.row_length); return 1;
    case GL_PACK_SKIP_ROWS: gl_set1(r, GL_K_INT, c->pack.skip_rows); return 1;
    case GL_PACK_SKIP_PIXELS: gl_set1(r, GL_K_INT, c->pack.skip_pixels); return 1;
    case GL_PACK_SWAP_BYTES: gl_set1(r, GL_K_ENUM, c->pack.swap_bytes); return 1;
    case GL_PACK_LSB_FIRST: gl_set1(r, GL_K_ENUM, c->pack.lsb_first); return 1;
    case GL_UNPACK_ALIGNMENT: gl_set1(r, GL_K_INT, c->unpack.alignment); return 1;
    case GL_UNPACK_ROW_LENGTH: gl_set1(r, GL_K_INT, c->unpack.row_length); return 1;
    case GL_UNPACK_SKIP_ROWS: gl_set1(r, GL_K_INT, c->unpack.skip_rows); return 1;
    case GL_UNPACK_SKIP_PIXELS: gl_set1(r, GL_K_INT, c->unpack.skip_pixels); return 1;
    case GL_UNPACK_SWAP_BYTES: gl_set1(r, GL_K_ENUM, c->unpack.swap_bytes); return 1;
    case GL_UNPACK_LSB_FIRST: gl_set1(r, GL_K_ENUM, c->unpack.lsb_first); return 1;
    case GL_DRAW_BUFFER: gl_set1(r, GL_K_ENUM, s->draw_buffer); return 1;
    case GL_READ_BUFFER: gl_set1(r, GL_K_ENUM, s->read_buffer); return 1;
    case GL_PERSPECTIVE_CORRECTION_HINT: gl_set1(r, GL_K_ENUM, s->hint[0]); return 1;
    case GL_POINT_SMOOTH_HINT: gl_set1(r, GL_K_ENUM, s->hint[1]); return 1;
    case GL_LINE_SMOOTH_HINT: gl_set1(r, GL_K_ENUM, s->hint[2]); return 1;
    case GL_POLYGON_SMOOTH_HINT: gl_set1(r, GL_K_ENUM, s->hint[3]); return 1;
    case GL_FOG_HINT: gl_set1(r, GL_K_ENUM, s->hint[4]); return 1;
    case GL_FOG_MODE: gl_set1(r, GL_K_ENUM, s->fog_mode); return 1;
    case GL_FOG_DENSITY: gl_set1(r, GL_K_INT, s->fog_density); return 1;
    case GL_FOG_START: gl_set1(r, GL_K_INT, s->fog_start); return 1;
    case GL_FOG_END: gl_set1(r, GL_K_INT, s->fog_end); return 1;
    case GL_FOG_INDEX: gl_set1(r, GL_K_INT, s->fog_index); return 1;
    case GL_FOG_COLOR:
        gl_set4(r, GL_K_COLOR, s->fog_color[0], s->fog_color[1], s->fog_color[2], s->fog_color[3]);
        return 1;
    case GL_LIGHT_MODEL_AMBIENT:
        gl_set4(r, GL_K_COLOR, s->lm_ambient[0], s->lm_ambient[1], s->lm_ambient[2], s->lm_ambient[3]);
        return 1;
    case GL_LIGHT_MODEL_LOCAL_VIEWER: gl_set1(r, GL_K_ENUM, s->lm_local); return 1;
    case GL_LIGHT_MODEL_TWO_SIDE: gl_set1(r, GL_K_ENUM, s->lm_two); return 1;
    case GL_LIGHT_MODEL_COLOR_CONTROL:  /* GL 1.2 table 6.11, GL_EXT_separate_specular_color's */
        if (!gl_has_sepspec()) break;
        gl_set1(r, GL_K_ENUM, s->light_color_control);
        return 1;
    case GL_COLOR_MATERIAL_FACE: gl_set1(r, GL_K_ENUM, s->cm_face); return 1;
    case GL_COLOR_MATERIAL_PARAMETER: gl_set1(r, GL_K_ENUM, s->cm_mode); return 1;
    case GL_FOG_DISTANCE_MODE_NV:
        if (!gl_caps_has_ext("GL_NV_fog_distance")) break;
        gl_set1(r, GL_K_ENUM, s->fog_dist);
        return 1;
    case GL_FOG_COORDINATE_SOURCE:      /* GL 1.4 table 6.9 */
        if (!gl_has_fogcoord()) break;
        gl_set1(r, GL_K_ENUM, s->fog_src);
        return 1;
    case GL_DOUBLEBUFFER: case GL_RGBA_MODE: gl_set1(r, GL_K_ENUM, 1); return 1;
    /* table 6.19: no pixel format has auxiliary buffers or is stereo */
    case GL_AUX_BUFFERS: gl_set1(r, GL_K_INT, 0); return 1;
    case GL_STEREO: gl_set1(r, GL_K_ENUM, GL_FALSE); return 1;
    case GL_TEXTURE_BINDING_2D: gl_set1(r, GL_K_ENUM, c->bound[c->active_unit]->name); return 1;
    case GL_TEXTURE_BINDING_CUBE_MAP_ARB:
        if (!gl_has_cube()) break;
        gl_set1(r, GL_K_ENUM, c->bound_cube[c->active_unit]->name);
        return 1;
    case GL_ACTIVE_TEXTURE_ARB:
    case GL_CLIENT_ACTIVE_TEXTURE_ARB:
        if (!gl_has_mtex()) break;
        gl_set1(r, GL_K_ENUM, GL_TEXTURE0_ARB + (pname == GL_ACTIVE_TEXTURE_ARB ? c->active_unit : c->client_unit));
        return 1;
    /* GL 1.3 (while it is in force): the transposed matrices (6.1.2; the
     * colour matrix's is the imaging subset's, X1), the multisample state
     * (3.2.1, 4.1.3), the compression hint (5.6) */
    case GL_TRANSPOSE_MODELVIEW_MATRIX:
    case GL_TRANSPOSE_PROJECTION_MATRIX:
    case GL_TRANSPOSE_TEXTURE_MATRIX:
        if (!gl_caps_core(13)) break;
        if (pname == GL_TRANSPOSE_MODELVIEW_MATRIX) setmt(r, &c->mv[c->mv_n - 1]);
        else if (pname == GL_TRANSPOSE_PROJECTION_MATRIX) setmt(r, &c->proj[c->proj_n - 1]);
        else setmt(r, &c->tex[c->active_unit][c->tex_n[c->active_unit] - 1]);
        return 1;
    case GL_SAMPLE_COVERAGE_VALUE:
        if (!gl_caps_core(13)) break;
        gl_set1(r, GL_K_INT, s->sample_coverage);
        return 1;
    case GL_SAMPLE_COVERAGE_INVERT:
        if (!gl_caps_core(13)) break;
        gl_set1(r, GL_K_ENUM, s->sample_invert);
        return 1;
    case GL_SAMPLE_BUFFERS: case GL_SAMPLES:
        /* the drawable's sample buffers as its pixel format has them
         * (docs/history/plans/msaa-plan.md WP2): 1 and its samples (P-D10: what the
         * buffers got); 0 and 0 without, the tab's forced FSAA included (P4) */
        if (!gl_caps_core(13)) break;
        if (c->dr && c->dr->app_ms) gl_set1(r, GL_K_INT, pname == GL_SAMPLE_BUFFERS ? 1.0 : (GLdouble)c->dr->ms);
        else gl_set1(r, GL_K_INT, 0);
        return 1;
    case GL_TEXTURE_COMPRESSION_HINT:
        if (!gl_caps_core(13)) break;
        gl_set1(r, GL_K_ENUM, s->hint_tex_compression);
        return 1;
    case GL_GENERATE_MIPMAP_HINT:       /* GL 1.4 (table 6.26; GL_SGIS_generate_mipmap) */
        if (!gl_has_genmip()) break;
        gl_set1(r, GL_K_ENUM, s->hint_genmip);
        return 1;
    case GL_VERTEX_ARRAY: case GL_NORMAL_ARRAY: case GL_COLOR_ARRAY: case GL_INDEX_ARRAY:
    case GL_TEXTURE_COORD_ARRAY: case GL_EDGE_FLAG_ARRAY:
    case GL_SECONDARY_COLOR_ARRAY: case GL_FOG_COORDINATE_ARRAY: {   /* GL 1.4's while in force (arrays.c) */
        GLboolean on = GL_FALSE;
        if (!gl_client_enabled(c, pname, &on)) break;
        gl_set1(r, GL_K_ENUM, on);
        return 1;
    }
    case GL_RED_BITS: case GL_GREEN_BITS: case GL_BLUE_BITS: case GL_ALPHA_BITS: case GL_DEPTH_BITS:
    case GL_STENCIL_BITS:
        gl_set1(r, GL_K_INT, bits(c, pname));
        return 1;
    }
    {
        GLint v;
        if (gl_array_query(c, pname, &v)) {     /* table 6.6, the lock */
            gl_set1(r, GL_K_ENUM, (GLdouble)v);
            return 1;
        }
    }
    if ((l = gl_caps_limit(pname)) != NULL) {
        /* GL_MAX_TEXTURE_UNITS: its row bounded by the shell's switch (gl_units) */
        gl_set4(r, GL_K_INT, pname == GL_MAX_TEXTURE_UNITS ? (GLfloat)gl_units() : l->v[0], l->v[1], 0, 0);
        r->n = l->n;
        return 1;
    }
    /* the state of the GL 1.1 completion's files (docs/history/plans/gl11-plan.md
     * 3.3): each file answers its own values, after the limits (which
     * only caps.c reports) */
    if (gl_list_get(c, pname, r) || gl_attrib_get(c, pname, r) || gl_pixel_get(c, pname, r) ||
        gl_rpos_get(c, pname, r) || gl_raster_get(c, pname, r) || gl_teximage_get(c, pname, r) ||
        gl_eval_get(c, pname, r) || gl_select_get(c, pname, r) || gl_index_get(c, pname, r) ||
        gl_accum_get(c, pname, r) || gl_texcomp_get(c, pname, r))
        return 1;
    if ((cap = gl_cap_index(pname)) >= 0) {   /* every enable is a boolean query too */
        gl_set1(r, GL_K_ENUM, gl_on(c, cap));
        return 1;
    }
    return 0;
}

static int get(struct gl_context *c, GLenum pname, struct gl_val *r)
{
    if (c->in_begin) {
        gl_error(c, GL_INVALID_OPERATION);
        return 0;
    }
    if (!query(c, pname, r)) {
        gl_error(c, GL_INVALID_ENUM);
        if (!(c->logged & GL_LOG_GET)) {
            c->logged |= GL_LOG_GET;
            gl_log("glGet(0x%x) not answered (not implemented, or not reported yet: caps.c)", pname);
        }
        return 0;
    }
    return 1;
}

/* 6.1.2: an enum, mask or boolean exactly; a colour component, depth
 * range or clear value or normal coordinate by table 2.6's INT row
 * inverted (f = (2c + 1) / (2^32 - 1): 1 is 2^31 - 1, -1 is -2^31; 0 is
 * 0, not the -1/2 the formula gives); any other value rounded to the
 * nearest integer; both clamped to the integer range */
static GLint to_int(const struct gl_val *r, u32 i)
{
    GLdouble v = r->v[i];
    if (r->kind == GL_K_ENUM) return (GLint)(GLuint)v;
    if (r->kind == GL_K_COLOR) {
        if (v == 0.0) return 0;
        v = (4294967295.0 * v - 1.0) / 2.0;
    }
    v = v < 0 ? v - 0.5 : v + 0.5;
    if (v >= 2147483647.0) return 2147483647;
    if (v <= -2147483648.0) return (GLint)0x80000000u;
    return (GLint)v;
}

void gli_GetIntegerv(struct gl_context *c, GLenum pname, GLint *out)
{
    struct gl_val r;
    u32 i;
    if (!out || !get(c, pname, &r)) return;
    for (i = 0; i < r.n; i++) out[i] = to_int(&r, i);
}

void gli_GetFloatv(struct gl_context *c, GLenum pname, GLfloat *out)
{
    struct gl_val r;
    u32 i;
    if (!out || !get(c, pname, &r)) return;
    for (i = 0; i < r.n; i++) out[i] = (GLfloat)r.v[i];
}

void gli_GetDoublev(struct gl_context *c, GLenum pname, GLdouble *out)
{
    struct gl_val r;
    u32 i;
    if (!out || !get(c, pname, &r)) return;
    for (i = 0; i < r.n; i++) out[i] = r.v[i];
}

void gli_GetBooleanv(struct gl_context *c, GLenum pname, GLboolean *out)
{
    struct gl_val r;
    u32 i;
    if (!out || !get(c, pname, &r)) return;
    for (i = 0; i < r.n; i++) out[i] = r.v[i] != 0.0 ? GL_TRUE : GL_FALSE;
}
