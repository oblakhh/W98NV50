/* SPDX-License-Identifier: MIT */
/*
 * state.c - the state tracker: GL 1.1's per-fragment and rasterisation
 * state with its initial values (GL 1.1 tables 6.x) and the dirty groups
 * the emitters follow (hwstate.c, gl_int.h GL_D_*). The pixel store is
 * pixel.c's, the display lists list.c's (docs/history/plans/gl11-plan.md WP0).
 *
 * Errors follow the specification: an enum outside the accepted set is
 * GL_INVALID_ENUM, a negative size GL_INVALID_VALUE, any of these between
 * glBegin and glEnd GL_INVALID_OPERATION, and the call has no other effect.
 */
#include "gl_int.h"

void gl_state_init(struct gl_context *c)
{
    struct gl_state *s = &c->st;
    memset(s, 0, sizeof *s);
    s->en = (1ull << GLC_DITHER) | (1ull << GLC_MULTISAMPLE);   /* the caps on by default (GL_MULTISAMPLE: 1.3) */
    s->clear_depth = 1.0f;
    s->depth_near = 0.0f;
    s->depth_far = 1.0f;
    s->shade_model = GL_SMOOTH;
    s->front_face = GL_CCW;
    s->cull_mode = GL_BACK;
    s->poly_front = s->poly_back = GL_FILL;
    s->alpha_func = GL_ALWAYS;
    s->blend_src = GL_ONE;
    s->blend_dst = GL_ZERO;
    s->depth_func = GL_LESS;
    s->depth_mask = GL_TRUE;
    s->color_mask[0] = s->color_mask[1] = s->color_mask[2] = s->color_mask[3] = GL_TRUE;
    s->stencil_func = GL_ALWAYS;
    s->stencil_vmask = s->stencil_wmask = ~0u;
    s->stencil_fail = s->stencil_zfail = s->stencil_zpass = GL_KEEP;
    s->line_width = s->point_size = 1.0f;
    s->draw_buffer = s->read_buffer = GL_BACK;   /* double-buffered (every pixel format is) */
    s->hint[0] = s->hint[1] = s->hint[2] = s->hint[3] = s->hint[4] = GL_DONT_CARE;
    s->fog_mode = GL_EXP;               /* table 6.8 */
    s->fog_density = 1.0f;
    s->fog_start = 0.0f;
    s->fog_end = 1.0f;
    s->fog_dist = GL_EYE_PLANE_ABSOLUTE_NV;
    gl_light_state_init(s);             /* tables 6.9-6.11 */
    gl_texgen_state_init(s);            /* table 6.14 */
    /* the GL 1.1 completion's state (gl_int.h; tables 6.12, 6.15-6.18) */
    s->line_stipple = 0xffff;
    s->line_repeat = 1;
    memset(s->poly_stipple, 0xff, sizeof s->poly_stipple);
    s->logic_op = GL_COPY;
    s->index_mask = ~0u;
    s->xfer.scale[0] = s->xfer.scale[1] = s->xfer.scale[2] = s->xfer.scale[3] = 1.0f;
    s->xfer.depth_scale = 1.0f;
    s->zoom_x = s->zoom_y = 1.0f;
    s->grid1_n = 1;
    s->grid1_u[1] = 1.0f;
    s->grid2_n[0] = s->grid2_n[1] = 1;
    s->grid2_u[1] = s->grid2_v[1] = 1.0f;
    /* GL 1.2 and 1.3 (gl_int.h; 1.3 tables 6.10, 6.13, 6.25) */
    s->light_color_control = GL_SINGLE_COLOR;
    s->hint_tex_compression = GL_DONT_CARE;
    s->sample_coverage = 1.0f;
    /* GL 1.4 (gl_int.h; 1.4 tables 6.8, 6.9, 6.12, 6.20, 6.24) */
    s->blend_eq = GL_FUNC_ADD;
    s->blend_src_a = GL_ONE;
    s->blend_dst_a = GL_ZERO;
    s->point_max = GL_POINT_SIZE_TOP;
    s->point_fade = 1.0f;
    s->point_atten[0] = 1.0f;
    s->fog_src = GL_FRAGMENT_DEPTH;
    s->hint_genmip = GL_DONT_CARE;
}

int gl_cap_index(GLenum cap)
{
    switch (cap) {
    case GL_ALPHA_TEST: return GLC_ALPHA_TEST;
    case GL_BLEND: return GLC_BLEND;
    case GL_CULL_FACE: return GLC_CULL_FACE;
    case GL_DEPTH_TEST: return GLC_DEPTH_TEST;
    case GL_DITHER: return GLC_DITHER;
    case GL_SCISSOR_TEST: return GLC_SCISSOR_TEST;
    case GL_STENCIL_TEST: return GLC_STENCIL_TEST;
    case GL_POLYGON_OFFSET_FILL: return GLC_POLYGON_OFFSET_FILL;
    case GL_POLYGON_OFFSET_LINE: return GLC_POLYGON_OFFSET_LINE;
    case GL_POLYGON_OFFSET_POINT: return GLC_POLYGON_OFFSET_POINT;
    case GL_LINE_SMOOTH: return GLC_LINE_SMOOTH;
    case GL_POINT_SMOOTH: return GLC_POINT_SMOOTH;
    case GL_TEXTURE_2D: return GLC_TEXTURE_2D;
    case GL_LIGHTING: return GLC_LIGHTING;
    case GL_FOG: return GLC_FOG;
    case GL_LINE_STIPPLE: return GLC_LINE_STIPPLE;
    case GL_POLYGON_STIPPLE: return GLC_POLYGON_STIPPLE;
    case GL_POLYGON_SMOOTH: return GLC_POLYGON_SMOOTH;
    case GL_COLOR_LOGIC_OP: return GLC_COLOR_LOGIC_OP;
    case GL_NORMALIZE: return GLC_NORMALIZE;
    case GL_COLOR_MATERIAL: return GLC_COLOR_MATERIAL;
    case GL_TEXTURE_1D: return GLC_TEXTURE_1D;
    case GL_TEXTURE_GEN_S: return GLC_TEXTURE_GEN_S;
    case GL_TEXTURE_GEN_T: return GLC_TEXTURE_GEN_T;
    case GL_TEXTURE_GEN_R: return GLC_TEXTURE_GEN_R;
    case GL_TEXTURE_GEN_Q: return GLC_TEXTURE_GEN_Q;
    case GL_AUTO_NORMAL: return GLC_AUTO_NORMAL;
    case GL_INDEX_LOGIC_OP: return GLC_INDEX_LOGIC_OP;
    case GL_RESCALE_NORMAL_EXT:         /* while caps.c has GL_EXT_rescale_normal or GL 1.2 is in force */
        return gl_has_rescale() ? GLC_RESCALE_NORMAL : -1;
    case GL_TEXTURE_CUBE_MAP_ARB:       /* while caps.c has GL_ARB_texture_cube_map or GL 1.3 is in force */
        return gl_has_cube() ? GLC_TEXTURE_CUBE_MAP : -1;
    /* GL 1.2 and 1.3's (docs/history/plans/gl13-plan.md 3.5): by version only */
    case GL_TEXTURE_3D: return gl_has_tex3d() ? GLC_TEXTURE_3D : -1;     /* GL 1.2, GL_EXT_texture3D */
    case GL_MULTISAMPLE: return gl_caps_core(13) ? GLC_MULTISAMPLE : -1;
    case GL_SAMPLE_ALPHA_TO_COVERAGE: return gl_caps_core(13) ? GLC_SAMPLE_ALPHA_TO_COVERAGE : -1;
    case GL_SAMPLE_ALPHA_TO_ONE: return gl_caps_core(13) ? GLC_SAMPLE_ALPHA_TO_ONE : -1;
    case GL_SAMPLE_COVERAGE: return gl_caps_core(13) ? GLC_SAMPLE_COVERAGE : -1;
    /* GL 1.4's (docs/history/plans/gl14-plan.md 3.5): by its row or version */
    case GL_COLOR_SUM: return gl_has_scolor() ? GLC_COLOR_SUM : -1;
    /* GL_EXT_shared_texture_palette (pal.c): by its row */
    case GL_SHARED_TEXTURE_PALETTE_EXT: return gl_has_shpal() ? GLC_SHARED_TEXTURE_PALETTE : -1;
    default:
        if (cap >= GL_CLIP_PLANE0 && cap <= GL_CLIP_PLANE5) return GLC_CLIP_PLANE0 + (int)(cap - GL_CLIP_PLANE0);
        if (cap >= GL_LIGHT0 && cap <= GL_LIGHT7) return GLC_LIGHT0 + (int)(cap - GL_LIGHT0);
        if (cap >= GL_MAP1_COLOR_4 && cap <= GL_MAP1_VERTEX_4) return GLC_MAP1_COLOR_4 + (int)(cap - GL_MAP1_COLOR_4);
        if (cap >= GL_MAP2_COLOR_4 && cap <= GL_MAP2_VERTEX_4) return GLC_MAP2_COLOR_4 + (int)(cap - GL_MAP2_COLOR_4);
        return -1;
    }
}

static u32 cap_dirty(int cap)
{
    switch (cap) {
    case GLC_ALPHA_TEST: case GLC_DEPTH_TEST: case GLC_STENCIL_TEST: return GL_D_ZSA;
    case GLC_BLEND: return GL_D_BLEND;
    case GLC_SCISSOR_TEST: return GL_D_SCISSOR;
    case GLC_DITHER: return GL_D_PROG;
    case GLC_FOG: return GL_D_PROG | GL_D_PSCONST;     /* ffmap.c: the keys' fog, its constants */
    case GLC_COLOR_SUM: return GL_D_PROG;               /* the keys' specular add (D4; WP5) */
    case GLC_TEXTURE_2D: case GLC_TEXTURE_CUBE_MAP: case GLC_TEXTURE_1D: case GLC_TEXTURE_3D:
        return GL_D_TEX;                /* gl_tex_validate decides whether the unit samples */
    case GLC_SHARED_TEXTURE_PALETTE: return GL_D_TEX;  /* the table an index texture reads (pal.c) */
    case GLC_CULL_FACE: case GLC_POLYGON_OFFSET_FILL: case GLC_POLYGON_OFFSET_LINE: case GLC_POLYGON_OFFSET_POINT:
    case GLC_LINE_SMOOTH: case GLC_POINT_SMOOTH: case GLC_LINE_STIPPLE: case GLC_POLYGON_STIPPLE:
    case GLC_POLYGON_SMOOTH:
        return GL_D_RAST;
    case GLC_COLOR_LOGIC_OP: return GL_D_BLEND;    /* the logic operation replaces blending (4.1.9) */
    /* GL 1.3's multisample enables (hwstate.c's GL_D_MS group;
     * docs/history/plans/msaa-plan.md WP2): GL_MULTISAMPLE also decides the
     * smoothing enables (3.3.2, 3.4.4, 3.5.6) */
    case GLC_MULTISAMPLE: return GL_D_MS | GL_D_RAST;
    case GLC_SAMPLE_ALPHA_TO_COVERAGE: case GLC_SAMPLE_ALPHA_TO_ONE: case GLC_SAMPLE_COVERAGE: return GL_D_MS;
    case GLC_LIGHTING: case GLC_NORMALIZE: case GLC_COLOR_MATERIAL: case GLC_RESCALE_NORMAL:
        return GL_D_PROG | GL_D_VSCONST;   /* ffmap.c: the lights, the material sources, their constants */
    case GLC_TEXTURE_GEN_S: case GLC_TEXTURE_GEN_T: case GLC_TEXTURE_GEN_R: case GLC_TEXTURE_GEN_Q:
        return GL_D_PROG | GL_D_VSCONST;   /* ffmap.c: the generated components, their planes */
    default:
        if (cap >= GLC_CLIP_PLANE0 && cap <= GLC_CLIP_PLANE5) return GL_D_PROG | GL_D_VSCONST;   /* ffmap.c */
        if (cap >= GLC_LIGHT0 && cap <= GLC_LIGHT7) return GL_D_PROG | GL_D_VSCONST;
        return 0;
    }
}

static void enable(struct gl_context *c, GLenum cap, int on)
{
    int i;
    u64 *en;
    GL_OUTSIDE(c);
    if ((i = gl_cap_index(cap)) < 0) {
        gl_error_enum(c, cap, (GLenum)on);
        return;
    }
    if (on && GLC_UNDRAWN(i) && !(gl_scr.cap_logged & (1ull << i))) {
        gl_scr.cap_logged |= 1ull << i;
        gl_log("glEnable(0x%x) not implemented: drawn as if it were off", cap);
    }
    if (i >= GLC_MAP1_COLOR_4) {        /* an evaluator map: its own word (gl_int.h GLC_EVAL_BIT) */
        if (on) c->st.eval_en |= GLC_EVAL_BIT(i);
        else c->st.eval_en &= ~GLC_EVAL_BIT(i);
        return;
    }
    /* GL_ARB_multitexture: the texture enables are the active unit's */
    en = ((GLC_UNIT_CAPS >> i) & 1) ? &c->st.unit_en[c->active_unit] : &c->st.en;
    if (i == GLC_COLOR_MATERIAL && !on) gl_light_track(c);  /* the material keeps the colour it tracked */
    if (on) *en |= 1ull << i;
    else *en &= ~(1ull << i);
    if (i == GLC_COLOR_MATERIAL && on) gl_light_track(c);   /* and takes the current one from now (2.13.3) */
    c->dirty |= cap_dirty(i);
}

void gli_Enable(struct gl_context *c, GLenum cap) { enable(c, cap, 1); }
void gli_Disable(struct gl_context *c, GLenum cap) { enable(c, cap, 0); }

GLboolean gli_IsEnabled(struct gl_context *c, GLenum cap)
{
    int i;
    GLboolean on;
    if (c->in_begin) {
        gl_error(c, GL_INVALID_OPERATION);
        return GL_FALSE;
    }
    if (gl_client_enabled(c, cap, &on)) return on;      /* GL_VERTEX_ARRAY ... (2.8) */
    if ((i = gl_cap_index(cap)) < 0) {
        gl_error(c, GL_INVALID_ENUM);
        return GL_FALSE;
    }
    return (GLboolean)gl_on(c, i);
}

/* ------------------------------------------------------------ clears */

void gli_ClearColor(struct gl_context *c, GLclampf r, GLclampf g, GLclampf b, GLclampf a)
{
    GL_OUTSIDE(c);
    c->st.clear_color[0] = gl_clampf(r);
    c->st.clear_color[1] = gl_clampf(g);
    c->st.clear_color[2] = gl_clampf(b);
    c->st.clear_color[3] = gl_clampf(a);
}

void gli_ClearDepth(struct gl_context *c, GLclampd d)
{
    GL_OUTSIDE(c);
    c->st.clear_depth = gl_clampf((GLfloat)d);
}

void gli_ClearStencil(struct gl_context *c, GLint s)
{
    GL_OUTSIDE(c);
    c->st.clear_stencil = s;
}

/* ------------------------------------------------------------ viewport, scissor */

void gli_Viewport(struct gl_context *c, GLint x, GLint y, GLsizei w, GLsizei h)
{
    GL_OUTSIDE(c);
    if (w < 0 || h < 0) {
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    /* 2.10.1: silently clamped to GL_MAX_VIEWPORT_DIMS */
    c->st.vp_x = x;
    c->st.vp_y = y;
    c->st.vp_w = w > GL_MAX_DIM ? GL_MAX_DIM : w;
    c->st.vp_h = h > GL_MAX_DIM ? GL_MAX_DIM : h;
    c->dirty |= GL_D_VIEWPORT;
}

void gli_DepthRange(struct gl_context *c, GLclampd n, GLclampd f)
{
    GL_OUTSIDE(c);
    c->st.depth_near = gl_clampf((GLfloat)n);
    c->st.depth_far = gl_clampf((GLfloat)f);
    c->dirty |= GL_D_VIEWPORT;
}

void gli_Scissor(struct gl_context *c, GLint x, GLint y, GLsizei w, GLsizei h)
{
    GL_OUTSIDE(c);
    if (w < 0 || h < 0) {
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    c->st.sc_x = x;
    c->st.sc_y = y;
    c->st.sc_w = w;
    c->st.sc_h = h;
    c->dirty |= GL_D_SCISSOR;
}

/* ------------------------------------------------------------ rasterisation */

void gli_ShadeModel(struct gl_context *c, GLenum m)
{
    GL_OUTSIDE(c);
    if (m != GL_FLAT && m != GL_SMOOTH) {
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
    if (c->st.shade_model != m) c->dirty |= GL_D_PROG;   /* the pixel program's colour inputs: flat or not (ffmap.c) */
    c->st.shade_model = m;
    c->dirty |= GL_D_RAST;
}

void gli_FrontFace(struct gl_context *c, GLenum m)
{
    GL_OUTSIDE(c);
    if (m != GL_CW && m != GL_CCW) {
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
    c->st.front_face = m;
    c->dirty |= GL_D_RAST;
}

void gli_CullFace(struct gl_context *c, GLenum m)
{
    GL_OUTSIDE(c);
    if (m != GL_FRONT && m != GL_BACK && m != GL_FRONT_AND_BACK) {
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
    c->st.cull_mode = m;
    c->dirty |= GL_D_RAST;
}

void gli_PolygonMode(struct gl_context *c, GLenum face, GLenum mode)
{
    GL_OUTSIDE(c);
    if ((face != GL_FRONT && face != GL_BACK && face != GL_FRONT_AND_BACK) ||
        (mode != GL_POINT && mode != GL_LINE && mode != GL_FILL)) {
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
    if (face != GL_BACK) c->st.poly_front = mode;
    if (face != GL_FRONT) c->st.poly_back = mode;
    c->dirty |= GL_D_RAST;
}

void gli_PolygonOffset(struct gl_context *c, GLfloat factor, GLfloat units)
{
    GL_OUTSIDE(c);
    c->st.offset_factor = factor;
    c->st.offset_units = units;
    c->dirty |= GL_D_RAST;
}

void gli_LineWidth(struct gl_context *c, GLfloat w)
{
    GL_OUTSIDE(c);
    if (!(w > 0.0f)) {
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    c->st.line_width = w;
    c->dirty |= GL_D_RAST;
}

void gli_PointSize(struct gl_context *c, GLfloat s)
{
    GL_OUTSIDE(c);
    if (!(s > 0.0f)) {
        gl_error(c, GL_INVALID_VALUE);
        return;
    }
    c->st.point_size = s;
    c->dirty |= GL_D_RAST;
    if (gl_point_atten(c)) c->dirty |= GL_D_VSCONST;   /* the attenuating program's size (ffmap.c) */
}

/* glPointParameterf, glPointParameterfv (GL 1.4 3.3; the i forms and the
 * ARB and EXT names derive from them, glext.in; docs/history/plans/gl14-plan.md
 * WP4) while gl_has_point_param: GL_POINT_SIZE_MIN, GL_POINT_SIZE_MAX and
 * GL_POINT_FADE_THRESHOLD_SIZE take one value, below 0 GL_INVALID_VALUE
 * (NaN too); GL_POINT_DISTANCE_ATTENUATION takes three, from the v forms
 * only (3.3 gives "params" for it; GL_INVALID_ENUM from the scalar forms).
 * The fade threshold is kept and changes nothing (D2). The sizes reach the
 * POINT_SIZE method (hwstate.c) and the vertex program's constants where
 * it attenuates (ffmap.c gl_point_atten) */
static void point_param(struct gl_context *c, GLenum pname, const GLfloat *v, int vec)
{
    struct gl_state *s = &c->st;
    GL_OUTSIDE(c);
    if (!gl_has_point_param()) {
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
    switch (pname) {
    case GL_POINT_SIZE_MIN: case GL_POINT_SIZE_MAX: case GL_POINT_FADE_THRESHOLD_SIZE:
        if (!v) return;
        if (!(v[0] >= 0.0f)) {
            gl_error(c, GL_INVALID_VALUE);
            return;
        }
        if (pname == GL_POINT_SIZE_MIN) s->point_min = v[0];
        else if (pname == GL_POINT_SIZE_MAX) s->point_max = v[0];
        else s->point_fade = v[0];
        break;
    case GL_POINT_DISTANCE_ATTENUATION:
        if (!vec) {
            gl_error(c, GL_INVALID_ENUM);
            return;
        }
        if (!v) return;
        s->point_atten[0] = v[0];
        s->point_atten[1] = v[1];
        s->point_atten[2] = v[2];
        break;
    default:
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
    c->dirty |= GL_D_RAST | GL_D_VSCONST;   /* POINT_SIZE; the program's constants (an attenuating one's keys: ffmap.c gl_ffmap_prim) */
}

void gli_PointParameterf(struct gl_context *c, GLenum pname, GLfloat param)
{
    point_param(c, pname, &param, 0);
}

void gli_PointParameterfv(struct gl_context *c, GLenum pname, const GLfloat *params)
{
    point_param(c, pname, params, 1);
}

/* ------------------------------------------------------------ fragment tests */

static int is_func(GLenum f)
{
    return f >= GL_NEVER && f <= GL_ALWAYS;
}

void gli_AlphaFunc(struct gl_context *c, GLenum func, GLclampf ref)
{
    GL_OUTSIDE(c);
    if (!is_func(func)) {
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
    c->st.alpha_func = func;
    c->st.alpha_ref = gl_clampf(ref);
    c->dirty |= GL_D_ZSA;
}

/* GL 1.4 4.1.7, table 4.1: every factor on both sides but
 * GL_SRC_ALPHA_SATURATE (source only); GL_SRC_COLOR and its complement as a
 * source and GL_DST_COLOR and its complement as a destination (blend
 * squaring, G.2) while gl_has_blend_square, the four constant factors
 * while gl_has_blend_color. Without them GL 1.1's tables 4.1 and 4.2:
 * SRC_COLOR and its complement destination factors only, DST_COLOR and
 * its complement source factors only. */
static int blend_factor_ok(GLenum f, int src)
{
    switch (f) {
    case GL_ZERO: case GL_ONE: case GL_SRC_ALPHA: case GL_ONE_MINUS_SRC_ALPHA: case GL_DST_ALPHA:
    case GL_ONE_MINUS_DST_ALPHA:
        return 1;
    case GL_SRC_COLOR: case GL_ONE_MINUS_SRC_COLOR: return !src || gl_has_blend_square();
    case GL_DST_COLOR: case GL_ONE_MINUS_DST_COLOR: return src || gl_has_blend_square();
    case GL_SRC_ALPHA_SATURATE: return src;
    case GL_CONSTANT_COLOR: case GL_ONE_MINUS_CONSTANT_COLOR: case GL_CONSTANT_ALPHA: case GL_ONE_MINUS_CONSTANT_ALPHA:
        return gl_has_blend_color();
    }
    return 0;
}

/* glBlendFuncSeparate (GL 1.4 4.1.7; glBlendFuncSeparateEXT derives from
 * it, glext.in): the colour and the alpha factor pairs apart; glBlendFunc
 * sets both pairs (GL_BLEND_SRC and GL_BLEND_DST are the colour pair's
 * names, GL_BLEND_SRC_RGB and _DST_RGB) */
void gli_BlendFuncSeparate(struct gl_context *c, GLenum sfactorRGB, GLenum dfactorRGB, GLenum sfactorAlpha,
                           GLenum dfactorAlpha)
{
    GL_OUTSIDE(c);
    if (!blend_factor_ok(sfactorRGB, 1) || !blend_factor_ok(dfactorRGB, 0) || !blend_factor_ok(sfactorAlpha, 1) ||
        !blend_factor_ok(dfactorAlpha, 0)) {
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
    c->st.blend_src = sfactorRGB;
    c->st.blend_dst = dfactorRGB;
    c->st.blend_src_a = sfactorAlpha;
    c->st.blend_dst_a = dfactorAlpha;
    c->dirty |= GL_D_BLEND;
}

void gli_BlendFunc(struct gl_context *c, GLenum s, GLenum d)
{
    GL_OUTSIDE(c);
    if (!blend_factor_ok(s, 1) || !blend_factor_ok(d, 0)) {
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
    c->st.blend_src = c->st.blend_src_a = s;
    c->st.blend_dst = c->st.blend_dst_a = d;
    c->dirty |= GL_D_BLEND;
}

/* glBlendColor (GL 1.4 4.1.7; glBlendColorEXT derives from it): the
 * constant colour, each component clamped to [0, 1] as it is kept
 * (GL_COLOR_BUFFER_BIT) */
void gli_BlendColor(struct gl_context *c, GLfloat red, GLfloat green, GLfloat blue, GLfloat alpha)
{
    GL_OUTSIDE(c);
    c->st.blend_color[0] = gl_clampf(red);
    c->st.blend_color[1] = gl_clampf(green);
    c->st.blend_color[2] = gl_clampf(blue);
    c->st.blend_color[3] = gl_clampf(alpha);
    c->dirty |= GL_D_BLEND;
}

/* glBlendEquation (GL 1.4 4.1.7; glBlendEquationEXT derives from it,
 * given by either blend equation row): GL_FUNC_ADD always, GL_MIN and
 * GL_MAX while gl_has_blend_minmax, the two subtractions while
 * gl_has_blend_subtract; one equation for colour and alpha (1.4 has no
 * separate one). The 3D class takes GL's numbers (hwstate.c blend). */
void gli_BlendEquation(struct gl_context *c, GLenum mode)
{
    int ok;
    GL_OUTSIDE(c);
    switch (mode) {
    case GL_FUNC_ADD: ok = 1; break;
    case GL_MIN: case GL_MAX: ok = gl_has_blend_minmax(); break;
    case GL_FUNC_SUBTRACT: case GL_FUNC_REVERSE_SUBTRACT: ok = gl_has_blend_subtract(); break;
    default: ok = 0; break;
    }
    if (!ok) {
        gl_error_enum(c, mode, 0);
        return;
    }
    c->st.blend_eq = mode;
    c->dirty |= GL_D_BLEND;
}

void gli_DepthFunc(struct gl_context *c, GLenum func)
{
    GL_OUTSIDE(c);
    if (!is_func(func)) {
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
    c->st.depth_func = func;
    c->dirty |= GL_D_ZSA;
}

void gli_DepthMask(struct gl_context *c, GLboolean m)
{
    GL_OUTSIDE(c);
    c->st.depth_mask = m ? GL_TRUE : GL_FALSE;
    c->dirty |= GL_D_ZSA;
}

void gli_ColorMask(struct gl_context *c, GLboolean r, GLboolean g, GLboolean b, GLboolean a)
{
    GL_OUTSIDE(c);
    c->st.color_mask[0] = r ? GL_TRUE : GL_FALSE;
    c->st.color_mask[1] = g ? GL_TRUE : GL_FALSE;
    c->st.color_mask[2] = b ? GL_TRUE : GL_FALSE;
    c->st.color_mask[3] = a ? GL_TRUE : GL_FALSE;
    c->dirty |= GL_D_BLEND;
}

void gli_StencilFunc(struct gl_context *c, GLenum func, GLint ref, GLuint mask)
{
    GL_OUTSIDE(c);
    if (!is_func(func)) {
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
    c->st.stencil_func = func;
    c->st.stencil_ref = ref;
    c->st.stencil_vmask = mask;
    c->dirty |= GL_D_ZSA;
}

/* GL 1.4 4.1.5: GL 1.1's six operations, and GL_INCR_WRAP and GL_DECR_WRAP
 * (incrementing and decrementing without saturation) while
 * gl_has_stencil_wrap; the 3D class takes GL's numbers (hwstate.c zsa:
 * NV50_3D_STENCIL_FRONT_OP_*_INCR_WRAP 0x8507, _DECR_WRAP 0x8508) */
static int is_stencil_op(GLenum op)
{
    if (op == GL_INCR_WRAP || op == GL_DECR_WRAP) return gl_has_stencil_wrap();
    return op == GL_KEEP || op == GL_ZERO || op == GL_REPLACE || op == GL_INCR || op == GL_DECR || op == GL_INVERT;
}

void gli_StencilOp(struct gl_context *c, GLenum fail, GLenum zfail, GLenum zpass)
{
    GL_OUTSIDE(c);
    if (!is_stencil_op(fail) || !is_stencil_op(zfail) || !is_stencil_op(zpass)) {
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
    c->st.stencil_fail = fail;
    c->st.stencil_zfail = zfail;
    c->st.stencil_zpass = zpass;
    c->dirty |= GL_D_ZSA;
}

void gli_StencilMask(struct gl_context *c, GLuint mask)
{
    GL_OUTSIDE(c);
    c->st.stencil_wmask = mask;
    c->dirty |= GL_D_ZSA;
}

/* ------------------------------------------------------------ fog (3.10) */

/* glFog: the fog state of table 6.8 and GL_NV_fog_distance's mode (while
 * caps.c has the extension). The colour is clamped to [0, 1] as it is
 * kept; a negative density is GL_INVALID_VALUE; GL_FOG_INDEX is kept for
 * colour-index mode, which no pixel format has. The fog itself is the
 * generators' table fog on GL's eye distance (ffmap.c). GL 1.4's
 * GL_FOG_COORDINATE_SOURCE (3.10, while gl_has_fogcoord: GL_EXT_fog_coord's
 * row or version 14): GL_FOG_COORDINATE or GL_FRAGMENT_DEPTH, any other
 * value GL_INVALID_ENUM (Mesa's fog.c); the program's fog input and the
 * immediate layout follow it (ffmap.c). */
static void fog(struct gl_context *c, GLenum pname, const GLfloat *v)
{
    struct gl_state *s = &c->st;
    GLenum e = (GLenum)(GLint)v[0];
    GL_OUTSIDE(c);
    switch (pname) {
    case GL_FOG_MODE:
        if (e != GL_LINEAR && e != GL_EXP && e != GL_EXP2) break;
        s->fog_mode = e;
        c->dirty |= GL_D_PROG;
        return;
    case GL_FOG_DENSITY:
        if (v[0] < 0.0f) {
            gl_error(c, GL_INVALID_VALUE);
            return;
        }
        s->fog_density = v[0];
        c->dirty |= GL_D_PSCONST;
        return;
    case GL_FOG_START:
        s->fog_start = v[0];
        c->dirty |= GL_D_PSCONST;
        return;
    case GL_FOG_END:
        s->fog_end = v[0];
        c->dirty |= GL_D_PSCONST;
        return;
    case GL_FOG_INDEX:
        s->fog_index = v[0];
        return;
    case GL_FOG_COLOR:
        s->fog_color[0] = gl_clampf(v[0]);
        s->fog_color[1] = gl_clampf(v[1]);
        s->fog_color[2] = gl_clampf(v[2]);
        s->fog_color[3] = gl_clampf(v[3]);
        c->dirty |= GL_D_PSCONST;
        return;
    case GL_FOG_DISTANCE_MODE_NV:
        if (!gl_caps_has_ext("GL_NV_fog_distance")) break;
        if (e != GL_EYE_RADIAL_NV && e != GL_EYE_PLANE && e != GL_EYE_PLANE_ABSOLUTE_NV) break;
        s->fog_dist = e;
        c->dirty |= GL_D_PROG;
        return;
    case GL_FOG_COORDINATE_SOURCE:
        if (!gl_has_fogcoord()) break;
        if (e != GL_FOG_COORDINATE && e != GL_FRAGMENT_DEPTH) break;
        s->fog_src = e;
        c->dirty |= GL_D_PROG;
        return;
    }
    gl_error(c, GL_INVALID_ENUM);
}

/* the scalar forms take one value; GL_FOG_COLOR has four (GL 1.1 Fog
 * section 3.10: glFog{if} take GL_FOG_MODE .. GL_FOG_INDEX) */
void gli_Fogf(struct gl_context *c, GLenum pname, GLfloat param)
{
    GLfloat v[4];
    if (pname == GL_FOG_COLOR) {
        GL_OUTSIDE(c);
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
    v[0] = param;
    v[1] = v[2] = v[3] = 0.0f;
    fog(c, pname, v);
}

void gli_Fogi(struct gl_context *c, GLenum pname, GLint param)
{
    gli_Fogf(c, pname, (GLfloat)param);
}

void gli_Fogfv(struct gl_context *c, GLenum pname, const GLfloat *params)
{
    GLfloat v[4];
    if (!params) return;
    v[0] = params[0];
    v[1] = v[2] = v[3] = 0.0f;
    if (pname == GL_FOG_COLOR) {
        v[1] = params[1];
        v[2] = params[2];
        v[3] = params[3];
    }
    fog(c, pname, v);
}

void gli_Fogiv(struct gl_context *c, GLenum pname, const GLint *params)
{
    GLfloat v[4];
    if (!params) return;
    if (pname == GL_FOG_COLOR) {    /* integers onto [-1, 1] (table 2.6), then clamped */
        v[0] = GL_NI(params[0]);
        v[1] = GL_NI(params[1]);
        v[2] = GL_NI(params[2]);
        v[3] = GL_NI(params[3]);
    } else {
        v[0] = (GLfloat)params[0];
        v[1] = v[2] = v[3] = 0.0f;
    }
    fog(c, pname, v);
}

/* ------------------------------------------------------------ hints, buffers */

/* glSampleCoverage (GL 1.3 4.1.3; GL_ARB_multisample's glSampleCoverageARB
 * is the same entry, glext.in): the value clamped to [0, 1] and the invert
 * flag kept and answered (GL_MULTISAMPLE_BIT). On a drawable with a pixel
 * format's sample buffers, while GL_MULTISAMPLE and GL_SAMPLE_COVERAGE are
 * on, they make hwstate.c's sample mask (docs/history/plans/msaa-plan.md P-D8: the
 * lowest floor(value x samples) samples, the others under invert); without
 * sample buffers 4.1.3 makes no change and MSAA_MASK stays every sample.
 * The driver's forced FSAA is below GL and follows none of them (P4). */
void gli_SampleCoverage(struct gl_context *c, GLclampf value, GLboolean invert)
{
    GL_OUTSIDE(c);
    c->st.sample_coverage = gl_clampf(value);
    c->st.sample_invert = (GLboolean)(invert ? GL_TRUE : GL_FALSE);
    c->dirty |= GL_D_MS;
}

/* 5.6: every GL 1.1 target is kept and answered by glGet; none changes
 * what gl/ draws. Interpolation is perspective-correct and fog is
 * computed per pixel (ffmap.c) whatever the hint, which is GL_NICEST's
 * choice; the smoothing hints have no effect on the hardware's own
 * smoothing. A mode gl/ does not follow is logged once a target and
 * process (GL_DONT_CARE never is). GL 1.3's GL_TEXTURE_COMPRESSION_HINT
 * (while 1.3 is in force) is kept and answered and never logs: no image
 * is compressed (texcomp.c, X3), so no mode has anything to follow. GL
 * 1.4's GL_GENERATE_MIPMAP_HINT (while gl_has_genmip) likewise: both of
 * genmip.c's paths are 2 x 2 box filters whatever it says (D12). */
void gli_Hint(struct gl_context *c, GLenum target, GLenum mode)
{
    static const char *const what[5] = {
        "interpolation stays perspective-correct", "the hardware's point smoothing as it is",
        "the hardware's line smoothing as it is", "polygons are not smoothed", "fog stays per pixel" };
    int i, follows;
    GL_OUTSIDE(c);
    switch (target) {
    case GL_PERSPECTIVE_CORRECTION_HINT: i = 0; break;
    case GL_POINT_SMOOTH_HINT: i = 1; break;
    case GL_LINE_SMOOTH_HINT: i = 2; break;
    case GL_POLYGON_SMOOTH_HINT: i = 3; break;
    case GL_FOG_HINT: i = 4; break;
    case GL_TEXTURE_COMPRESSION_HINT:
        if (gl_caps_core(13)) {
            i = 5;
            break;
        }
        gl_error(c, GL_INVALID_ENUM);
        return;
    case GL_GENERATE_MIPMAP_HINT:
        if (gl_has_genmip()) {
            i = 6;
            break;
        }
        /* fall through */
    default: gl_error(c, GL_INVALID_ENUM); return;
    }
    if (mode != GL_DONT_CARE && mode != GL_FASTEST && mode != GL_NICEST) {
        gl_error(c, GL_INVALID_ENUM);
        return;
    }
    if (i == 5) {
        c->st.hint_tex_compression = mode;
        return;
    }
    if (i == 6) {                       /* GL 1.4 (5.6): kept, chooses nothing (genmip.c, D12) */
        c->st.hint_genmip = mode;
        return;
    }
    c->st.hint[i] = mode;
    follows = mode == GL_DONT_CARE || (mode == GL_NICEST && (i == 0 || i == 4));
    if (!follows && !(gl_scr.hint_logged & (1u << i))) {
        gl_scr.hint_logged |= (u8)(1u << i);
        gl_log("glHint(0x%x, 0x%x) kept, not followed: %s", target, mode, what[i]);
    }
}

/* Every pixel format is double-buffered and not stereo (plan 6): the
 * front, the back and the left buffers are the back buffer gl/ draws into
 * (4.5: GL_FRONT is presented at glFlush/glFinish from G6 on); right and
 * aux buffers do not exist. GL_NONE writes no colour (hwstate.c). */
static int buffer_ok(GLenum b)
{
    switch (b) {
    case GL_NONE: case GL_FRONT: case GL_BACK: case GL_LEFT: case GL_FRONT_LEFT: case GL_BACK_LEFT:
    case GL_FRONT_AND_BACK:
        return 1;
    }
    return 0;
}

void gli_DrawBuffer(struct gl_context *c, GLenum b)
{
    GL_OUTSIDE(c);
    if (!buffer_ok(b)) {
        gl_error(c, (b >= GL_FRONT_LEFT && b <= GL_AUX0 + 3) ? GL_INVALID_OPERATION : GL_INVALID_ENUM);
        return;
    }
    c->st.draw_buffer = b;
    c->dirty |= GL_D_BLEND;
}

void gli_ReadBuffer(struct gl_context *c, GLenum b)
{
    GL_OUTSIDE(c);
    if (!buffer_ok(b) || b == GL_NONE || b == GL_FRONT_AND_BACK) {
        gl_error(c, (b >= GL_FRONT_LEFT && b <= GL_AUX0 + 3) ? GL_INVALID_OPERATION : GL_INVALID_ENUM);
        return;
    }
    c->st.read_buffer = b;
}

/* ------------------------------------------------------------ stipples, logic op, edge flag (WP5) */

/* 3.4.2: the pattern and its repeat factor, clamped to [1, 256]; the
 * hardware takes them as LINE_STIPPLE = pattern << 8 | factor - 1
 * (hwstate.c raster) */
void gli_LineStipple(struct gl_context *c, GLint factor, GLushort pattern)
{
    GL_OUTSIDE(c);
    c->st.line_stipple = pattern;
    c->st.line_repeat = factor < 1 ? 1 : factor > 256 ? 256 : factor;
    c->dirty |= GL_D_RAST;
}

/* Where bit j of row i of a 32 x 32 GL_BITMAP image lies under the pixel
 * store ps (3.6.1, 3.6.4: rows of k = a ceil(l / 8a) bytes, l the row
 * length or 32; skip_rows whole rows and skip_pixels bits first; the bits
 * of a byte from the most significant one unless GL_UNPACK_LSB_FIRST;
 * swap bytes does not apply to bitmaps). The byte, and its bit's mask. */
static const GLubyte *stipple_bit(const struct gl_pixelstore *ps, const GLubyte *base, u32 i, u32 j, u32 *mask)
{
    u32 l = ps->row_length > 0 ? (u32)ps->row_length : 32u, a = ps->alignment > 0 ? (u32)ps->alignment : 1u;
    u32 k = a * ((l + 8 * a - 1) / (8 * a));
    u32 b = (ps->skip_pixels > 0 ? (u32)ps->skip_pixels : 0u) + j;
    u32 row = (ps->skip_rows > 0 ? (u32)ps->skip_rows : 0u) + i;
    *mask = ps->lsb_first ? 1u << (b & 7u) : 0x80u >> (b & 7u);
    return base + (size_t)row * k + b / 8u;
}

/* 2.6.2, 3.5.2: the pattern unpacked as a 32 x 32 GL_BITMAP image with the
 * unpack state; kept as gl_int.h says (row 0 the lowest, bit 31 the
 * leftmost pixel) and sent through hwstate.c, whose rows follow the
 * drawable's height */
void gli_PolygonStipple(struct gl_context *c, const GLubyte *mask)
{
    u32 i, j, m;
    GL_OUTSIDE(c);
    if (!mask) return;
    for (i = 0; i < 32; i++) {
        u32 w = 0;
        for (j = 0; j < 32; j++)
            if (*stipple_bit(&c->unpack, mask, i, j, &m) & m) w |= 0x80000000u >> j;
        c->st.poly_stipple[i] = w;
    }
    c->dirty |= GL_D_STIPPLE;
}

/* 6.1.7: the pattern packed as a 32 x 32 GL_BITMAP image with the pack
 * state; the bits of the image only are written */
void gli_GetPolygonStipple(struct gl_context *c, GLubyte *mask)
{
    u32 i, j, m;
    GL_OUTSIDE(c);
    if (!mask) return;
    for (i = 0; i < 32; i++)
        for (j = 0; j < 32; j++) {
            GLubyte *p = (GLubyte *)stipple_bit(&c->pack, mask, i, j, &m);
            if (c->st.poly_stipple[i] & (0x80000000u >> j)) *p = (GLubyte)(*p | m);
            else *p = (GLubyte)(*p & ~m);
        }
}

/* 4.1.9: the sixteen operations, GL's numbers as the 3D class takes them
 * (LOGIC_OP_CLEAR .. LOGIC_OP_SET, nouveau_gldefs.h nvgl_logicop_func) */
void gli_LogicOp(struct gl_context *c, GLenum opcode)
{
    GL_OUTSIDE(c);
    if (opcode < GL_CLEAR || opcode > GL_SET) {
        gl_error_enum(c, opcode, 0);
        return;
    }
    c->st.logic_op = opcode;
    c->dirty |= GL_D_BLEND;
}

/* 2.6.2: the current edge flag, also between glBegin and glEnd (imm.c
 * keeps it a vertex); glEdgeFlagv derives from it */
void gli_EdgeFlag(struct gl_context *c, GLboolean flag)
{
    c->edge = flag ? GL_TRUE : GL_FALSE;
}

/* glGet of the state above (gl_int.h, get.c's chain; tables 6.5, 6.12,
 * 6.15) */
int gl_raster_get(struct gl_context *c, GLenum pname, struct gl_val *r)
{
    switch (pname) {
    case GL_LINE_STIPPLE_PATTERN: gl_set1(r, GL_K_ENUM, c->st.line_stipple); return 1;
    case GL_LINE_STIPPLE_REPEAT: gl_set1(r, GL_K_INT, c->st.line_repeat); return 1;
    case GL_LOGIC_OP_MODE: gl_set1(r, GL_K_ENUM, c->st.logic_op); return 1;
    case GL_EDGE_FLAG: gl_set1(r, GL_K_ENUM, c->edge); return 1;
    }
    return 0;
}
