/* SPDX-License-Identifier: MIT */
/*
 * attrib.c - the attribute stacks (GL 1.1 6.1.14; docs/history/plans/gl11-plan.md
 * WP2): glPushAttrib, glPopAttrib, glPushClientAttrib, glPopClientAttrib,
 * their depths for glGet, and gl_drv_copy for DrvCopyContext.
 *
 * Each stack has GL_ATTRIB_DEPTH (GL_CATTRIB_DEPTH) entries, allocated at
 * the first push; a push beyond is GL_STACK_OVERFLOW, a pop of an empty
 * stack GL_STACK_UNDERFLOW, both without another effect, and the server
 * pair is GL_INVALID_OPERATION between glBegin and glEnd. An entry holds
 * its mask and a copy of everything a group can restore: the whole state
 * block (struct gl_state), the current values, the matrix mode, each
 * texture unit's environment and bindings with the bound objects'
 * parameters, the list base. A pop restores only the groups of its mask,
 * by the Attribute column of GL 1.1's tables 6.5-6.33:
 *
 * - The state block by its field table (gl_attrib_fields, attrib.h): every
 *   field has exactly one group, except the three enable words, which are
 *   restored a bit at a time: an enable belongs to GL_ENABLE_BIT and to its
 *   own group (GL_FOG belongs to GL_FOG_BIT too, the texture enables of
 *   every unit to GL_TEXTURE_BIT, the map enables to GL_EVAL_BIT).
 *   test_gl_attrib.c fails on a field of struct gl_state without a row.
 * - GL_CURRENT_BIT: the colour (as given and in bytes), the texture
 *   coordinates of every unit (with what the compact layout and the q mask
 *   keep of them), the normal, the index, the edge flag, GL 1.4's
 *   secondary colour and fog coordinate, the raster position with its
 *   valid bit (and its secondary colour).
 * - GL_TRANSFORM_BIT: the matrix mode (the matrices are not attribute
 *   state); the clip planes are kept in eye coordinates and come back as
 *   they were, not through the modelview of the pop.
 * - GL_TEXTURE_BIT: the active unit (GL_ARB_multitexture), each unit's
 *   environment, combine state and LOD bias, its 1D, 2D and cube map
 *   bindings and the parameters of the objects bound at the push. As
 *   Mesa's attrib.c does, a binding comes back by its name (glBindTexture:
 *   a name deleted since is bound anew, as an empty object) and the saved
 *   parameters go into the object then bound, through glTexParameter for
 *   each one that differs, so the setters' own bookkeeping (versions, the
 *   TIC entry of a new base level) runs. The default objects (name 0) are
 *   the context's own and get their parameters back the same way.
 * - GL_LIST_BIT: the list base.
 *
 * Then the dirty groups of every popped group (hwstate.c, draw.c re-emit
 * them at the next draw) and GL_COLOR_MATERIAL's tracking: an enable that
 * goes off keeps the colour it tracked (state.c enable), one that is on
 * after the pop gives the tracked material the current colour (2.13.3).
 *
 * The client stack (glPushClientAttrib): GL_CLIENT_PIXEL_STORE_BIT both
 * pixel stores; GL_CLIENT_VERTEX_ARRAY_BIT the arrays (enables, pointers,
 * sizes, types, strides), the client unit and GL_EXT_compiled_vertex_array's
 * lock (its range is the extension's vertex-array state, as Mesa keeps it);
 * a pop drops the locked copies as a gl*Pointer call does (arrays.c).
 *
 * gl_drv_copy (wglCopyContext, DrvCopyContext) is a push of the groups on
 * the source and their pop on the destination, through the same functions:
 * texture bindings are names in the destination's namespace.
 */
#include "attrib.h"
#include <stddef.h>

/* ------------------------------------------------------------ what a group holds */

#define SF(f, g) { (u16)offsetof(struct gl_state, f), (u16)sizeof(((struct gl_state *)0)->f), \
                   (u8)__alignof__(((struct gl_state *)0)->f), g, #f }

/* struct gl_state, every field in its order with its group (GL 1.1 tables
 * 6.5-6.33; the extensions' additions where gl/ keeps them) */
const struct gl_attrib_field gl_attrib_fields[] = {
    SF(en, 0),                                  /* the enables: gl_attrib_cap_group */
    SF(unit_en, 0),
    SF(clear_color, GL_COLOR_BUFFER_BIT),
    SF(clear_depth, GL_DEPTH_BUFFER_BIT),
    SF(clear_stencil, GL_STENCIL_BUFFER_BIT),
    SF(vp_x, GL_VIEWPORT_BIT),
    SF(vp_y, GL_VIEWPORT_BIT),
    SF(vp_w, GL_VIEWPORT_BIT),
    SF(vp_h, GL_VIEWPORT_BIT),
    SF(depth_near, GL_VIEWPORT_BIT),
    SF(depth_far, GL_VIEWPORT_BIT),
    SF(sc_x, GL_SCISSOR_BIT),
    SF(sc_y, GL_SCISSOR_BIT),
    SF(sc_w, GL_SCISSOR_BIT),
    SF(sc_h, GL_SCISSOR_BIT),
    SF(shade_model, GL_LIGHTING_BIT),
    SF(front_face, GL_POLYGON_BIT),
    SF(cull_mode, GL_POLYGON_BIT),
    SF(poly_front, GL_POLYGON_BIT),
    SF(poly_back, GL_POLYGON_BIT),
    SF(offset_factor, GL_POLYGON_BIT),
    SF(offset_units, GL_POLYGON_BIT),
    SF(alpha_func, GL_COLOR_BUFFER_BIT),
    SF(alpha_ref, GL_COLOR_BUFFER_BIT),
    SF(blend_src, GL_COLOR_BUFFER_BIT),
    SF(blend_dst, GL_COLOR_BUFFER_BIT),
    SF(depth_func, GL_DEPTH_BUFFER_BIT),
    SF(depth_mask, GL_DEPTH_BUFFER_BIT),
    SF(color_mask, GL_COLOR_BUFFER_BIT),
    SF(stencil_func, GL_STENCIL_BUFFER_BIT),
    SF(stencil_ref, GL_STENCIL_BUFFER_BIT),
    SF(stencil_vmask, GL_STENCIL_BUFFER_BIT),
    SF(stencil_wmask, GL_STENCIL_BUFFER_BIT),
    SF(stencil_fail, GL_STENCIL_BUFFER_BIT),
    SF(stencil_zfail, GL_STENCIL_BUFFER_BIT),
    SF(stencil_zpass, GL_STENCIL_BUFFER_BIT),
    SF(line_width, GL_LINE_BIT),
    SF(point_size, GL_POINT_BIT),
    SF(draw_buffer, GL_COLOR_BUFFER_BIT),
    SF(read_buffer, GL_PIXEL_MODE_BIT),
    SF(hint, GL_HINT_BIT),
    SF(clip, GL_TRANSFORM_BIT),
    SF(fog_mode, GL_FOG_BIT),
    SF(fog_dist, GL_FOG_BIT),                   /* GL_NV_fog_distance: "fog" */
    SF(fog_density, GL_FOG_BIT),
    SF(fog_start, GL_FOG_BIT),
    SF(fog_end, GL_FOG_BIT),
    SF(fog_index, GL_FOG_BIT),
    SF(fog_color, GL_FOG_BIT),
    SF(light, GL_LIGHTING_BIT),
    SF(mat, GL_LIGHTING_BIT),
    SF(lm_ambient, GL_LIGHTING_BIT),
    SF(lm_local, GL_LIGHTING_BIT),
    SF(lm_two, GL_LIGHTING_BIT),
    SF(cm_face, GL_LIGHTING_BIT),
    SF(cm_mode, GL_LIGHTING_BIT),
    SF(gen_mode, GL_TEXTURE_BIT),
    SF(gen_obj, GL_TEXTURE_BIT),
    SF(gen_eye, GL_TEXTURE_BIT),
    SF(line_stipple, GL_LINE_BIT),
    SF(line_repeat, GL_LINE_BIT),
    SF(poly_stipple, GL_POLYGON_STIPPLE_BIT),
    SF(logic_op, GL_COLOR_BUFFER_BIT),
    SF(index_mask, GL_COLOR_BUFFER_BIT),
    SF(clear_index, GL_COLOR_BUFFER_BIT),
    SF(clear_accum, GL_ACCUM_BUFFER_BIT),
    SF(xfer, GL_PIXEL_MODE_BIT),
    SF(zoom_x, GL_PIXEL_MODE_BIT),
    SF(zoom_y, GL_PIXEL_MODE_BIT),
    SF(eval_en, 0),
    SF(grid1_n, GL_EVAL_BIT),
    SF(grid1_u, GL_EVAL_BIT),
    SF(grid2_n, GL_EVAL_BIT),
    SF(grid2_u, GL_EVAL_BIT),
    SF(grid2_v, GL_EVAL_BIT),
    /* GL 1.2 and 1.3 (docs/history/plans/gl13-plan.md 3.5; 1.3 tables 6.10, 6.13, 6.25) */
    SF(light_color_control, GL_LIGHTING_BIT),
    SF(hint_tex_compression, GL_HINT_BIT),
    SF(sample_coverage, GL_MULTISAMPLE_BIT),
    SF(sample_invert, GL_MULTISAMPLE_BIT),
    /* GL 1.4 (docs/history/plans/gl14-plan.md 3.5; 1.4 tables 6.9, 6.12, 6.20, 6.24) */
    SF(blend_color, GL_COLOR_BUFFER_BIT),
    SF(blend_eq, GL_COLOR_BUFFER_BIT),
    SF(blend_src_a, GL_COLOR_BUFFER_BIT),
    SF(blend_dst_a, GL_COLOR_BUFFER_BIT),
    SF(point_min, GL_POINT_BIT),
    SF(point_max, GL_POINT_BIT),
    SF(point_fade, GL_POINT_BIT),
    SF(point_atten, GL_POINT_BIT),
    SF(fog_src, GL_FOG_BIT),
    SF(hint_genmip, GL_HINT_BIT),
};
const u32 gl_attrib_nfields = sizeof gl_attrib_fields / sizeof gl_attrib_fields[0];

/* the GL 1.1 groups and GL 1.3's GL_MULTISAMPLE_BIT (GL_ALL_ATTRIB_BITS is
 * all ones; bits beyond these are ignored). The multisample group's state
 * is reachable only at 1.3 (gl_caps_core): before, its pop restores what
 * nothing can change */
#define GROUPS (GL_CURRENT_BIT | GL_POINT_BIT | GL_LINE_BIT | GL_POLYGON_BIT | GL_POLYGON_STIPPLE_BIT | \
                GL_PIXEL_MODE_BIT | GL_LIGHTING_BIT | GL_FOG_BIT | GL_DEPTH_BUFFER_BIT | GL_ACCUM_BUFFER_BIT | \
                GL_STENCIL_BUFFER_BIT | GL_VIEWPORT_BIT | GL_TRANSFORM_BIT | GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT | \
                GL_HINT_BIT | GL_EVAL_BIT | GL_LIST_BIT | GL_TEXTURE_BIT | GL_SCISSOR_BIT | GL_MULTISAMPLE_BIT)

u32 gl_attrib_cap_group(int cap)
{
    switch (cap) {
    case GLC_ALPHA_TEST: case GLC_BLEND: case GLC_DITHER: case GLC_COLOR_LOGIC_OP: case GLC_INDEX_LOGIC_OP:
        return GL_COLOR_BUFFER_BIT;
    case GLC_CULL_FACE: case GLC_POLYGON_OFFSET_FILL: case GLC_POLYGON_OFFSET_LINE: case GLC_POLYGON_OFFSET_POINT:
    case GLC_POLYGON_SMOOTH: case GLC_POLYGON_STIPPLE:
        return GL_POLYGON_BIT;
    case GLC_DEPTH_TEST: return GL_DEPTH_BUFFER_BIT;
    case GLC_SCISSOR_TEST: return GL_SCISSOR_BIT;
    case GLC_STENCIL_TEST: return GL_STENCIL_BUFFER_BIT;
    case GLC_LINE_SMOOTH: case GLC_LINE_STIPPLE: return GL_LINE_BIT;
    case GLC_POINT_SMOOTH: return GL_POINT_BIT;
    case GLC_TEXTURE_1D: case GLC_TEXTURE_2D: case GLC_TEXTURE_CUBE_MAP: case GLC_TEXTURE_3D:
    case GLC_TEXTURE_GEN_S: case GLC_TEXTURE_GEN_T: case GLC_TEXTURE_GEN_R: case GLC_TEXTURE_GEN_Q:
    case GLC_SHARED_TEXTURE_PALETTE:    /* GL_EXT_shared_texture_palette: "texture/enable" */
        return GL_TEXTURE_BIT;
    case GLC_FOG: case GLC_COLOR_SUM: return GL_FOG_BIT;   /* 1.4 table 6.9: GL_COLOR_SUM "fog/enable" */
    case GLC_LIGHTING: case GLC_COLOR_MATERIAL: return GL_LIGHTING_BIT;
    case GLC_NORMALIZE: case GLC_RESCALE_NORMAL: return GL_TRANSFORM_BIT;   /* GL_EXT_rescale_normal: "transform/enable" */
    case GLC_AUTO_NORMAL: return GL_EVAL_BIT;
    case GLC_MULTISAMPLE: case GLC_SAMPLE_ALPHA_TO_COVERAGE: case GLC_SAMPLE_ALPHA_TO_ONE: case GLC_SAMPLE_COVERAGE:
        return GL_MULTISAMPLE_BIT;      /* 1.3 table 6.25: "multisample/enable" */
    }
    if (cap >= GLC_CLIP_PLANE0 && cap <= GLC_CLIP_PLANE5) return GL_TRANSFORM_BIT;
    if (cap >= GLC_LIGHT0 && cap <= GLC_LIGHT7) return GL_LIGHTING_BIT;
    if (cap >= GLC_MAP1_COLOR_4 && cap < GLC_END) return GL_EVAL_BIT;
    return 0;
}

/* the enables of gl_state.en and unit_en a pop of `mask` restores */
static u64 caps_of(u32 mask)
{
    u64 m = 0;
    int i;
    for (i = 0; i < GLC_COUNT; i++)
        if ((mask & GL_ENABLE_BIT) || (mask & gl_attrib_cap_group(i))) m |= 1ull << i;
    return m;
}

/* what the hardware gets again after a group comes back (gl_int.h GL_D_*):
 * the groups each setter of the group's state marks, and a little more */
static u32 dirty_of(u32 mask)
{
    u32 d = 0;
    if (mask & GL_CURRENT_BIT) d |= GL_D_PROG | GL_D_VSCONST;  /* q masks; the tracked material */
    if (mask & (GL_POINT_BIT | GL_LINE_BIT | GL_POLYGON_BIT | GL_POLYGON_STIPPLE_BIT)) d |= GL_D_RAST | GL_D_PROG;
    if (mask & GL_POINT_BIT) d |= GL_D_VSCONST;   /* an attenuating program's point constants (ffmap.c) */
    if (mask & GL_POLYGON_STIPPLE_BIT) d |= GL_D_STIPPLE;  /* the pattern's own group (hwstate.c stipple) */
    if (mask & GL_LIGHTING_BIT) d |= GL_D_PROG | GL_D_VSCONST | GL_D_RAST;
    if (mask & GL_FOG_BIT) d |= GL_D_PROG | GL_D_PSCONST;
    if (mask & (GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT)) d |= GL_D_ZSA;
    if (mask & GL_VIEWPORT_BIT) d |= GL_D_VIEWPORT;
    if (mask & GL_SCISSOR_BIT) d |= GL_D_SCISSOR;
    if (mask & GL_TRANSFORM_BIT) d |= GL_D_PROG | GL_D_VSCONST;
    if (mask & GL_COLOR_BUFFER_BIT) d |= GL_D_ZSA | GL_D_BLEND | GL_D_PROG | GL_D_RAST;
    if (mask & GL_HINT_BIT) d |= GL_D_PROG;
    if (mask & GL_TEXTURE_BIT) d |= GL_D_TEX | GL_D_PROG | GL_D_VSCONST | GL_D_PSCONST;
    if (mask & GL_ENABLE_BIT)
        d |= GL_D_ZSA | GL_D_BLEND | GL_D_SCISSOR | GL_D_PROG | GL_D_VSCONST | GL_D_PSCONST | GL_D_TEX | GL_D_RAST;
    /* the multisample enables and glSampleCoverage's values (hwstate.c's
     * GL_D_MS; GL_MULTISAMPLE decides the smoothing too) */
    if (mask & (GL_MULTISAMPLE_BIT | GL_ENABLE_BIT)) d |= GL_D_MS | GL_D_RAST;
    return d;
}

/* ------------------------------------------------------------ the entries */

enum { TT_1D, TT_2D, TT_CUBE, TT_3D, TT_N };
static const GLenum tt_target[TT_N] = { GL_TEXTURE_1D, GL_TEXTURE_2D, GL_TEXTURE_CUBE_MAP_ARB, GL_TEXTURE_3D };

/* a bound texture object's parameters (table 6.15 and the extensions'
 * additions: GL_TEXTURE_BIT) */
struct gl_texparams {
    u8 have;                        /* the unit has the target (1D: once tex.c sets bound_1d up) */
    GLuint name;
    GLenum min_filter, mag_filter, wrap_s, wrap_t, wrap_r;
    GLfloat border[4];
    GLfloat priority, max_aniso;
    GLint base_level, max_level;
    GLfloat min_lod, max_lod;
    /* GL 1.4 (docs/history/plans/gl14-plan.md 3.5) */
    GLfloat lod_bias;
    GLboolean gen_mipmap;
    GLenum depth_mode, compare_mode, compare_func;
};

struct gl_attrib_entry {
    GLbitfield mask;
    struct gl_state st;
    /* GL_CURRENT_BIT (table 6.5) */
    GLfloat color[4];
    GLubyte color_ub[4];
    GLfloat tc[GL_TEX_UNITS][4], tcv[GL_TEX_UNITS][2];
    u8 tc_qmask;
    GLfloat normal[3];
    GLfloat index;
    GLboolean edge;
    GLfloat scolor[4], fogcoord;        /* GL 1.4 */
    GLubyte scolor_ub[4];
    struct gl_rpos rpos;
    /* GL_TRANSFORM_BIT */
    GLenum matrix_mode;
    /* GL_TEXTURE_BIT */
    u32 active_unit;
    GLenum env_mode[GL_TEX_UNITS];
    GLfloat env_color[GL_TEX_UNITS][4];
    struct gl_combine comb[GL_TEX_UNITS];
    GLfloat lod_bias[GL_TEX_UNITS];
    struct gl_texparams tex[GL_TEX_UNITS][TT_N];
    /* GL_LIST_BIT */
    GLuint list_base;
};

struct gl_cattrib_entry {
    GLbitfield mask;
    struct gl_pixelstore pack, unpack;  /* GL_CLIENT_PIXEL_STORE_BIT */
    struct gl_array arr[GL_ARR_COUNT];  /* GL_CLIENT_VERTEX_ARRAY_BIT */
    u32 client_unit;
    u8 locked;
    u32 lock_first, lock_count, lock_mask;
};

static struct gl_texobj *bound_of(const struct gl_context *c, u32 u, u32 t)
{
    return t == TT_1D ? c->bound_1d[u] : t == TT_2D ? c->bound[u] : t == TT_CUBE ? c->bound_cube[u] : c->bound_3d[u];
}

static void save_params(struct gl_texparams *p, const struct gl_texobj *o)
{
    if (!(p->have = o != NULL)) return;
    p->name = o->name;
    p->min_filter = o->min_filter;
    p->mag_filter = o->mag_filter;
    p->wrap_s = o->wrap_s;
    p->wrap_t = o->wrap_t;
    p->wrap_r = o->wrap_r;
    memcpy(p->border, o->border, sizeof p->border);
    p->priority = o->priority;
    p->max_aniso = o->max_aniso;
    p->base_level = o->base_level;
    p->max_level = o->max_level;
    p->min_lod = o->min_lod;
    p->max_lod = o->max_lod;
    p->lod_bias = o->lod_bias;
    p->gen_mipmap = o->gen_mipmap;
    p->depth_mode = o->depth_mode;
    p->compare_mode = o->compare_mode;
    p->compare_func = o->compare_func;
}

/* what a push of `mask` keeps (everything a group can restore: the pop
 * picks its groups) */
static void save(const struct gl_context *c, struct gl_attrib_entry *e, GLbitfield mask)
{
    u32 u, t;
    e->mask = mask;
    e->st = c->st;
    memcpy(e->color, c->color, sizeof e->color);
    memcpy(e->color_ub, c->color_ub, sizeof e->color_ub);
    memcpy(e->tc, c->tc, sizeof e->tc);
    memcpy(e->tcv, c->tcv, sizeof e->tcv);
    e->tc_qmask = c->tc_qmask;
    memcpy(e->normal, c->normal, sizeof e->normal);
    e->index = c->index;
    e->edge = c->edge;
    memcpy(e->scolor, c->scolor, sizeof e->scolor);
    memcpy(e->scolor_ub, c->scolor_ub, sizeof e->scolor_ub);
    e->fogcoord = c->fogcoord;
    e->rpos = c->rpos;
    e->matrix_mode = c->matrix_mode;
    e->active_unit = c->active_unit;
    memcpy(e->env_mode, c->env_mode, sizeof e->env_mode);
    memcpy(e->env_color, c->env_color, sizeof e->env_color);
    memcpy(e->comb, c->comb, sizeof e->comb);
    memcpy(e->lod_bias, c->lod_bias, sizeof e->lod_bias);
    for (u = 0; u < GL_TEX_UNITS; u++)
        for (t = 0; t < TT_N; t++) save_params(&e->tex[u][t], (mask & GL_TEXTURE_BIT) ? bound_of(c, u, t) : NULL);
    e->list_base = c->list.base;
}

/* ------------------------------------------------------------ the groups */

/* the state block's fields of the groups of mask, the enables bit by bit */
static void pop_state(struct gl_context *c, const struct gl_state *s, u32 mask)
{
    u8 *d = (u8 *)&c->st;
    const u8 *from = (const u8 *)s;
    u64 m = caps_of(mask), um = m & GLC_UNIT_CAPS;
    u32 i, u;
    for (i = 0; i < gl_attrib_nfields; i++) {
        const struct gl_attrib_field *f = &gl_attrib_fields[i];
        if (f->group & mask) memcpy(d + f->off, from + f->off, f->size);
    }
    c->st.en = (c->st.en & ~m) | (s->en & m);
    for (u = 0; u < GL_TEX_UNITS; u++) c->st.unit_en[u] = (c->st.unit_en[u] & ~um) | (s->unit_en[u] & um);
    if (mask & (GL_ENABLE_BIT | GL_EVAL_BIT)) c->st.eval_en = s->eval_en;
}

static void pop_current(struct gl_context *c, const struct gl_attrib_entry *e)
{
    memcpy(c->color, e->color, sizeof c->color);
    memcpy(c->color_ub, e->color_ub, sizeof c->color_ub);
    memcpy(c->tc, e->tc, sizeof c->tc);
    memcpy(c->tcv, e->tcv, sizeof c->tcv);
    c->tc_qmask = e->tc_qmask;
    memcpy(c->normal, e->normal, sizeof c->normal);
    c->index = e->index;
    c->edge = e->edge;
    memcpy(c->scolor, e->scolor, sizeof c->scolor);
    memcpy(c->scolor_ub, e->scolor_ub, sizeof c->scolor_ub);
    c->fogcoord = e->fogcoord;
    c->rpos = e->rpos;                  /* with its valid bit */
}

/* the saved parameters into the object now bound to unit u's target
 * (c->active_unit is u): glTexParameter of each one that differs */
static void pop_params(struct gl_context *c, GLenum target, const struct gl_texobj *o, const struct gl_texparams *p)
{
    GLfloat v[4];
#define PE(field, pname) do { if (o->field != p->field) { v[0] = (GLfloat)p->field; gli_TexParameterfv(c, target, pname, v); } } while (0)
#define PF(field, pname) do { if (gl_fui(o->field) != gl_fui(p->field)) { v[0] = p->field; gli_TexParameterfv(c, target, pname, v); } } while (0)
    PE(min_filter, GL_TEXTURE_MIN_FILTER);
    PE(mag_filter, GL_TEXTURE_MAG_FILTER);
    PE(wrap_s, GL_TEXTURE_WRAP_S);
    PE(wrap_t, GL_TEXTURE_WRAP_T);
    PE(wrap_r, GL_TEXTURE_WRAP_R);
    if (memcmp(o->border, p->border, sizeof p->border)) {
        memcpy(v, p->border, sizeof v);
        gli_TexParameterfv(c, target, GL_TEXTURE_BORDER_COLOR, v);
    }
    PF(priority, GL_TEXTURE_PRIORITY);
    PF(max_aniso, GL_TEXTURE_MAX_ANISOTROPY_EXT);
    /* GL_SGIS_texture_lod: the base level before the maximum keeps a
     * valid pair at each step */
    PE(base_level, GL_TEXTURE_BASE_LEVEL);
    PE(max_level, GL_TEXTURE_MAX_LEVEL);
    PF(min_lod, GL_TEXTURE_MIN_LOD);
    PF(max_lod, GL_TEXTURE_MAX_LOD);
    /* GL 1.4's (table 6.15): none differs before its package makes it
     * settable (WP2, WP6, WP7), so no glTexParameter runs for them before */
    PF(lod_bias, GL_TEXTURE_LOD_BIAS);
    PE(gen_mipmap, GL_GENERATE_MIPMAP);
    PE(depth_mode, GL_DEPTH_TEXTURE_MODE);
    PE(compare_mode, GL_TEXTURE_COMPARE_MODE);
    PE(compare_func, GL_TEXTURE_COMPARE_FUNC);
#undef PE
#undef PF
}

/* every unit's (GL 1.4 6.1.14: pushed from TEXTURE0 up, popped from the
 * last unit down to TEXTURE0) */
static void pop_texture(struct gl_context *c, const struct gl_attrib_entry *e)
{
    GLenum err = c->error;              /* a pop raises no error of its own (a binding that fails is logged) */
    u32 u, t;
    for (u = GL_TEX_UNITS; u-- > 0;) {
        c->active_unit = u;             /* what glBindTexture and glTexParameter act on */
        for (t = 0; t < TT_N; t++) {
            const struct gl_texparams *p = &e->tex[u][t];
            struct gl_texobj *o = bound_of(c, u, t);
            if (!p->have || !o) continue;
            if (o->name != p->name) {
                gli_BindTexture(c, tt_target[t], p->name);
                o = bound_of(c, u, t);
            }
            if (o && o->name == p->name) pop_params(c, tt_target[t], o, p);
        }
    }
    c->active_unit = e->active_unit;
    memcpy(c->env_mode, e->env_mode, sizeof c->env_mode);
    memcpy(c->env_color, e->env_color, sizeof c->env_color);
    memcpy(c->comb, e->comb, sizeof c->comb);
    memcpy(c->lod_bias, e->lod_bias, sizeof c->lod_bias);
    c->error = err;
}

/* the groups of mask from entry e into c, then the dirty groups and the
 * colour material (the file's head) */
static void restore(struct gl_context *c, const struct gl_attrib_entry *e, u32 mask)
{
    mask &= GROUPS;
    /* GL_COLOR_MATERIAL going off: the material keeps the colour it
     * tracked (state.c enable); a restored material replaces it below */
    if (gl_on(c, GLC_COLOR_MATERIAL) && ((caps_of(mask) >> GLC_COLOR_MATERIAL) & 1) &&
        !((e->st.en >> GLC_COLOR_MATERIAL) & 1))
        gl_light_track(c);
    pop_state(c, &e->st, mask);
    if (mask & GL_CURRENT_BIT) pop_current(c, e);
    if (mask & GL_TRANSFORM_BIT) c->matrix_mode = e->matrix_mode;
    if (mask & GL_TEXTURE_BIT) pop_texture(c, e);
    if (mask & GL_LIST_BIT) c->list.base = e->list_base;
    if (gl_on(c, GLC_COLOR_MATERIAL)) gl_light_track(c);    /* 2.13.3: it tracks the current colour */
    c->dirty |= dirty_of(mask);
}

/* ------------------------------------------------------------ entries */

void gli_PushAttrib(struct gl_context *c, GLbitfield mask)
{
    GL_OUTSIDE(c);
    if (c->attrib_n >= GL_ATTRIB_DEPTH) {
        gl_error(c, GL_STACK_OVERFLOW);
        return;
    }
    if (!c->attrib &&
        !(c->attrib = (struct gl_attrib_entry *)gl_alloc(GL_ATTRIB_DEPTH * (u32)sizeof(struct gl_attrib_entry)))) {
        gl_error(c, GL_OUT_OF_MEMORY);
        return;
    }
    save(c, &c->attrib[c->attrib_n], mask);
    c->attrib_n++;
}

void gli_PopAttrib(struct gl_context *c)
{
    GL_OUTSIDE(c);
    if (!c->attrib_n) {
        gl_error(c, GL_STACK_UNDERFLOW);
        return;
    }
    c->attrib_n--;
    restore(c, &c->attrib[c->attrib_n], c->attrib[c->attrib_n].mask);
}

/* glPushClientAttrib and glPopClientAttrib are client state (2.8): no
 * glBegin check, as for the other client state commands (arrays.c) */
void gli_PushClientAttrib(struct gl_context *c, GLbitfield mask)
{
    struct gl_cattrib_entry *e;
    if (c->cattrib_n >= GL_CATTRIB_DEPTH) {
        gl_error(c, GL_STACK_OVERFLOW);
        return;
    }
    if (!c->cattrib &&
        !(c->cattrib = (struct gl_cattrib_entry *)gl_alloc(GL_CATTRIB_DEPTH * (u32)sizeof(struct gl_cattrib_entry)))) {
        gl_error(c, GL_OUT_OF_MEMORY);
        return;
    }
    e = &c->cattrib[c->cattrib_n++];
    e->mask = mask;
    e->pack = c->pack;
    e->unpack = c->unpack;
    memcpy(e->arr, c->arr, sizeof e->arr);
    e->client_unit = c->client_unit;
    e->locked = c->locked;
    e->lock_first = c->lock_first;
    e->lock_count = c->lock_count;
    e->lock_mask = c->lock_mask;
}

void gli_PopClientAttrib(struct gl_context *c)
{
    const struct gl_cattrib_entry *e;
    u32 a;
    if (!c->cattrib_n) {
        gl_error(c, GL_STACK_UNDERFLOW);
        return;
    }
    e = &c->cattrib[--c->cattrib_n];
    if (e->mask & GL_CLIENT_PIXEL_STORE_BIT) {
        c->pack = e->pack;
        c->unpack = e->unpack;
    }
    if (e->mask & GL_CLIENT_VERTEX_ARRAY_BIT) {
        memcpy(c->arr, e->arr, sizeof c->arr);
        c->client_unit = e->client_unit;
        c->locked = e->locked;
        c->lock_first = e->lock_first;
        c->lock_count = e->lock_count;
        c->lock_mask = e->lock_mask;
        for (a = 0; a < GL_ARR_COUNT; a++) c->lk[a].valid = 0;   /* as gl*Pointer drops them (arrays.c) */
        c->dirty |= GL_D_VTXBIND;
    }
}

/* ------------------------------------------------------------ hooks (gl_int.h, gl_drv.h) */

int gl_drv_copy(struct gl_context *src, struct gl_context *dst, u32 mask)
{
    struct gl_attrib_entry *e;
    if (!src || !dst) return 1;
    if (src == dst) return 0;
    if (dst->in_begin) return 1;
    if (!(e = (struct gl_attrib_entry *)gl_alloc((u32)sizeof *e))) return 1;
    save(src, e, mask);
    restore(dst, e, mask);
    gl_free(e);
    if (!(dst->logged & GL_LOG_COPYCTX)) {
        dst->logged |= GL_LOG_COPYCTX;
        gl_log("DrvCopyContext: the groups 0x%x copied (texture bindings by name)", mask);
    }
    return 0;
}

void gl_attrib_context_fini(struct gl_context *c)
{
    gl_free(c->attrib);
    c->attrib = NULL;
    c->attrib_n = 0;
    gl_free(c->cattrib);
    c->cattrib = NULL;
    c->cattrib_n = 0;
}

int gl_attrib_get(struct gl_context *c, GLenum pname, struct gl_val *r)
{
    switch (pname) {
    case GL_ATTRIB_STACK_DEPTH: gl_set1(r, GL_K_INT, c->attrib_n); return 1;
    case GL_CLIENT_ATTRIB_STACK_DEPTH: gl_set1(r, GL_K_INT, c->cattrib_n); return 1;
    }
    return 0;
}
