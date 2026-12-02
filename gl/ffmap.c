/* SPDX-License-Identifier: MIT */
/*
 * ffmap.c - GL state into the fixed-function generators' state block
 * (struct ff_d3d_state, shader/frontend/keys.h) and their constants
 * (shader/frontend/ffconst.h); docs/history/plans/opengl-plan.md 4.2, 4.5.
 *
 * This is the one place where GL meets the generators' Direct3D-style
 * state. G1 maps untextured, unlit drawing:
 *   - the vertex: position and the primary colour of the immediate layout
 *     (gl_int.h struct gl_vtx; FF_DECL_DIFFUSE), no lighting, no fog, no
 *     clip planes, no point size output (GL's point size is the
 *     POINT_SIZE method, hwstate.c; but see GL 1.4's attenuation below);
 *   - the pixel: no texture stage (stage 0 DISABLE: the colour is the
 *     interpolated primary colour, ffps.c), GL_DITHER as D3D's
 *     DITHERENABLE into a 16-bpp target (4.5).
 * G5 adds texture unit 0: when gl_tex_validate found TEXTURE_2D on and
 * the bound texture complete (c->unit_on), stage 0 samples TEXCOORD0
 * through a 2D texture and combines it with the fragment's colour as the
 * environment mode and the texture's base format say (tex.c
 * gl_tex_env_stage, GL 1.1 table 3.11); the environment colour is the
 * stage's constant (D3DTA_CONSTANT, FFPS_C_TSSCONST(0)). Otherwise stage 0
 * is off (3.8.10: an incomplete texture as if its unit were disabled).
 * G8 adds the second unit (GL_ARB_multitexture: unit u is stage u, a unit
 * that is off before one that is on passes the colour through) and the
 * user clip planes (the generators' CLIPDIST outputs against the planes in
 * eye coordinates, which is their view space). G10 adds fog (3.10): the
 * generators' table fog (D3DFOG_LINEAR/EXP/EXP2, the factor per pixel
 * after the texture stages, rgb only) on GL's eye-space distance instead
 * of Direct3D's z or w (gl_ffmap_keys: ff_fog_distance), |z_eye| per
 * fragment by default and GL_NV_fog_distance's other modes; the colour,
 * start, end and density are the pixel constants. G18 adds the combine
 * environment (GL_EXT/ARB_texture_env_combine, GL_NV_texture_env_combine4;
 * tex.c gl_tex_combine_stage): each function, source and operand as the
 * stage's operation and arguments, GL_RGB_SCALE and GL_ALPHA_SCALE as
 * Direct3D's 2X and 4X operations where it has them and as the stage's
 * shift where it has not, combine4's sums of two products and its
 * GL_ZERO and GL_TEXTUREn_ARB sources as the generators' OpenGL
 * operations and selectors (keys.h ff_tss.gl). G21 adds lighting
 * (2.13): GL's lights as the generators' by type (w = 0 directional, a
 * cutoff of 180 a point light, else a spot light; light_order), the
 * material and the light model as their constants, GL_COLOR_MATERIAL as
 * the material sources (the vertex colour), and GL's own rules where they
 * are not Direct3D's through ff_gl_vertex (shader/frontend/keys.h: the
 * viewer at +z, GL's spot and specular term, GL 1.1's single colour).
 * GL 1.2's GL_SEPARATE_SPECULAR_COLOR (2.13.1, 3.9) is the key without
 * FFVS_GLL_SUMSPEC: the specular term is the vertex program's COLOR1
 * (BCOLOR1) and the pixel program adds it after the stages (specular_add).
 * GL_LIGHT_MODEL_TWO_SIDE is the generators' second lighting sum
 * (FFVS_GLL_TWOSIDE): the back material beside the front one in the
 * constants, the colour material by its face in the key (gl_back), the
 * back colours selected by the hardware (draw.c VERTEX_TWO_SIDE_ENABLE).
 * The position keeps its w (gl_pos_w): the program divides the eye
 * coordinates by their w where GL takes a point (the lights, the local
 * viewer, the reflection vector, a point's distance).
 * GL 1.4's point parameters (3.3; docs/history/plans/gl14-plan.md D3): a draw that
 * makes points (gl_ffmap_prim) while the distance attenuation is not
 * (1, 0, 0) asks for the generators' point size with Direct3D's scale
 * (draw_points, point_scale_enable; ffvs.c gen_point): size * sqrt(1 / (a
 * + b d + c d^2)) with the viewport-height constant 1, d the distance of
 * the eye point (eye coordinates / w), clamped to the point range
 * (gl_point_range) in the program; the program's PSIZE output is then the
 * hardware's size (the linkage's SEMANTIC_PTSZ) and the POINT_SIZE method
 * plays no part. Otherwise the CPU's clamped size is POINT_SIZE (hwstate.c).
 * GL 1.4's secondary colour (2.13.1, 3.9; docs/history/plans/gl14-plan.md D4) is
 * Direct3D's specular colour to the generators: without lighting the
 * current secondary colour or its array is the declaration's COLOR1
 * (FF_DECL_SPECULAR) and the pixel program adds its RGB after the stages
 * and before fog (specular_add) while GL_COLOR_SUM is on; with lighting
 * the colour sum is always applied (3.9) and the secondary colour is the
 * lit one (1.2's separate specular colour above, 0 under GL_SINGLE_COLOR),
 * the vertex's own not read. GL 1.4's fog coordinate (3.10, D5): under
 * GL_FOG_COORDINATE_SOURCE GL_FOG_COORDINATE the vertex program passes
 * the vertex's fog coordinate (ff_fog_distance FF_FOGDIST_COORD: the
 * input FOG0, the array or the current value) and the pixel program fogs
 * by it as it is; GL_NV_fog_distance's mode plays no part then.
 * GL 1.4's depth compare (3.8.14; docs/history/plans/gl14-plan.md WP7, D10, D11):
 * a unit that compares (tex.c unit_shadow: a complete depth texture under
 * GL_COMPARE_R_TO_TEXTURE) is an OpenGL stage (ff_tss.gl) with
 * ff_tss.shadow, which ff_build_keys turns into the stage's
 * ffps_stage.shadow (its 2D lookup carries the reference: (s / q, t / q,
 * sat(r / q)) where it projects, else (s, t, sat(r)), the generator's own
 * division and clamp); its coordinates have four components, so r reaches
 * TEXCOORDu (gl_ffmap_needs asks the wide layout for them as for a cube
 * map). The function is the sampler's (tex.c tsc_of) and the depth mode
 * the TIC's swizzle; the environment takes the texture as one of the
 * mode's base format (unit_base).
 * Four texture units (docs/history/plans/gl14-plan.md WP9): units 2 and 3 are
 * stages 2 and 3 as units 0 and 1 are stages 0 and 1; the generators have
 * Direct3D's eight stages, so the keys, the texture matrices and planes
 * (FFVS_C_TEXMAT(u), FFVS_C_TEXGEN(u)) and the environment colours
 * (FFPS_C_TSSCONST(u)) take them as they are (no key change: a draw on
 * units 0 and 1 has the keys it had). Their coordinates reach the program
 * from an array, the current value or the wide4 immediate layout only
 * (gl_ffmap_needs GL_NEED_UNITS4: the compact and wide layouts carry
 * units 0 and 1).
 *
 * Matrices: the generators compute v'.j = dp4(v, c[base + j]) and store
 * a Direct3D (row-vector) matrix by its columns; for GL's column-vector
 * matrices that is row j of the GL matrix (m[j], m[4 + j], m[8 + j],
 * m[12 + j]). World-view is the modelview, the projection GL's own: clip
 * z stays in [-w, w] and the hardware clips it there (hwstate.c,
 * DEPTH_CLIP_NEGATIVE_Z 0, Mesa's clip_halfz = false), so no extra matrix.
 */
#include "gl_int.h"
#include "frontend/ffconst.h"
#include "hw/nv50_defs.h"
#include "ir/ir.h"

/* ------------------------------------------------------------ lighting */

/* the enabled lights in the generators' slot order (directional, point,
 * spot: keys.h ff_build_keys's, so its light_order is the identity):
 * idx[k] is the GL light of slot k, type[k] its D3DLIGHTTYPE */
static u32 lights_sorted(const struct gl_context *c, u8 idx[GL_LIGHTS], u32 type[GL_LIGHTS])
{
    static const u32 order[3] = { FF_D3DLIGHT_DIRECTIONAL, FF_D3DLIGHT_POINT, FF_D3DLIGHT_SPOT };
    u32 n = 0, pass, i;
    if (!gl_on(c, GLC_LIGHTING)) return 0;
    for (pass = 0; pass < 3; pass++)
        for (i = 0; i < GL_LIGHTS; i++) {
            const struct gl_light *l = &c->st.light[i];
            u32 t;
            if (!((c->st.en >> (GLC_LIGHT0 + i)) & 1)) continue;
            t = l->pos[3] == 0.0f ? FF_D3DLIGHT_DIRECTIONAL : l->cutoff == 180.0f ? FF_D3DLIGHT_POINT : FF_D3DLIGHT_SPOT;
            if (t != order[pass]) continue;
            idx[n] = (u8)i;
            type[n] = t;
            n++;
        }
    return n;
}

static int rgb_zero(const GLfloat *v)
{
    return v[0] == 0.0f && v[1] == 0.0f && v[2] == 0.0f;
}

/* does GL_COLOR_MATERIAL track components of face f's material (0 front, 1 back) */
static int cm_tracks(const struct gl_context *c, u32 f)
{
    return gl_on(c, GLC_COLOR_MATERIAL) && c->st.cm_face != (f ? GL_FRONT : GL_BACK);
}

/* is there a specular term at all on face f: a light with a specular
 * colour and the face's material with one (or the colour material
 * tracking it) */
static int specular_on(const struct gl_context *c, const u8 *idx, u32 n, u32 f)
{
    u32 k;
    int lit = 0;
    for (k = 0; k < n; k++)
        if (!rgb_zero(c->st.light[idx[k]].specular)) lit = 1;
    if (!lit) return 0;
    if (cm_tracks(c, f) && c->st.cm_mode == GL_SPECULAR) return 1;
    return !rgb_zero(c->st.mat[f].specular);
}

/* the back face under two-sided lighting (ffvs_key.gl_back): the
 * components of its material that are the vertex colour, and whether it
 * has a specular term */
static u8 back_face(const struct gl_context *c)
{
    u8 idx[GL_LIGHTS], b = 0;
    u32 type[GL_LIGHTS], n = lights_sorted(c, idx, type);
    if (specular_on(c, idx, n, 1)) b |= FFVS_GLB_SPEC;
    if (cm_tracks(c, 1)) {
        switch (c->st.cm_mode) {
        case GL_AMBIENT: b |= FFVS_GLB_AMBIENT; break;
        case GL_DIFFUSE: b |= FFVS_GLB_DIFFUSE; break;
        case GL_SPECULAR: b |= FFVS_GLB_SPECULAR; break;
        case GL_EMISSION: b |= FFVS_GLB_EMISSIVE; break;
        default: b |= FFVS_GLB_AMBIENT | FFVS_GLB_DIFFUSE; break;
        }
    }
    return b;
}

static void lighting(const struct gl_context *c, struct ff_d3d_state *s)
{
    u8 idx[GL_LIGHTS];
    u32 src = FF_D3DMCS_COLOR1;
    s->lighting = 1;
    s->nlights = lights_sorted(c, idx, s->light_type);
    s->specular_enable = specular_on(c, idx, s->nlights, 0) ? 1u : 0u;
    s->local_viewer = c->st.lm_local ? 1u : 0u;
    s->color_vertex = 1;
    /* GL_COLOR_MATERIAL (2.13.3): the front material's tracked components
     * are the vertex colour; the rest is the material (the back face's:
     * back_face) */
    s->ambient_src = s->diffuse_src = s->specular_src = s->emissive_src = FF_D3DMCS_MATERIAL;
    if (cm_tracks(c, 0)) {
        switch (c->st.cm_mode) {
        case GL_AMBIENT: s->ambient_src = src; break;
        case GL_DIFFUSE: s->diffuse_src = src; break;
        case GL_SPECULAR: s->specular_src = src; break;
        case GL_EMISSION: s->emissive_src = src; break;
        default: s->ambient_src = s->diffuse_src = src; break;
        }
    }
}

/* ------------------------------------------------------------ texture coordinates */

/* the components of unit u that are generated: bit k for s, t, r, q */
static u32 gen_mask(const struct gl_context *c, u32 u)
{
    return (u32)(c->st.unit_en[u] >> GLC_TEXTURE_GEN_S) & 15u;
}

static u8 glgen_of(GLenum m)
{
    switch (m) {
    case GL_OBJECT_LINEAR: return FFVS_GLGEN_OBJECT;
    case GL_EYE_LINEAR: return FFVS_GLGEN_EYE;
    case GL_SPHERE_MAP: return FFVS_GLGEN_SPHERE;
    case GL_REFLECTION_MAP_ARB: return FFVS_GLGEN_REFLECTION;   /* GL_ARB_texture_cube_map (texgen.c) */
    case GL_NORMAL_MAP_ARB: return FFVS_GLGEN_NORMAL;
    }
    return FFVS_GLGEN_NONE;
}

/* a unit that may sample (the enables; gl_tex_validate decides) */
static int unit_maybe(const struct gl_context *c, u32 u)
{
    return gl_unit_on(c, u, GLC_TEXTURE_2D) || gl_unit_on(c, u, GLC_TEXTURE_CUBE_MAP) ||
           gl_unit_on(c, u, GLC_TEXTURE_1D) || gl_unit_on(c, u, GLC_TEXTURE_3D);
}

/* GL 1.4 3.9: the vertex's secondary colour reaches the colour sum without
 * lighting while GL_COLOR_SUM is on (with lighting the sum is the lit
 * colour's, whatever the enable says) */
static int scolor_read(const struct gl_context *c)
{
    return gl_on(c, GLC_COLOR_SUM) && !gl_on(c, GLC_LIGHTING);
}

/* GL 1.4 3.10: fog by the fog coordinate */
static int fogcoord_read(const struct gl_context *c)
{
    return gl_on(c, GLC_FOG) && c->st.fog_src == GL_FOG_COORDINATE;
}

u32 gl_ffmap_needs(const struct gl_context *c)
{
    u32 need = 0, u, k;
    if (gl_on(c, GLC_LIGHTING) && ((c->st.en >> GLC_LIGHT0) & ((1u << GL_LIGHTS) - 1u))) need |= GL_NEED_NORMAL;
    if (scolor_read(c)) need |= GL_NEED_SCOLOR;
    if (fogcoord_read(c)) need |= GL_NEED_FOG;
    for (u = 0; u < GL_TEX_UNITS; u++) {
        u32 gen;
        if (!unit_maybe(c, u)) continue;
        if (u >= 2) need |= GL_NEED_UNITS4;    /* the wide4 layout carries its coordinates (WP9) */
        gen = gen_mask(c, u);
        /* a cube map's direction, a 3D texture's r and a depth compare's
         * reference (GL 1.4 3.8.14: r) need all four */
        if (gen || gl_texmat_on(c, u) || gl_unit_on(c, u, GLC_TEXTURE_CUBE_MAP) || gl_unit_on(c, u, GLC_TEXTURE_3D) ||
            gl_tex_unit_compares(c, u))
            need |= GL_NEED_TC4(u);
        for (k = 0; k < 4; k++)
            if (((gen >> k) & 1) && glgen_of(c->st.gen_mode[u][k]) >= FFVS_GLGEN_SPHERE) need |= GL_NEED_NORMAL;
    }
    return need;
}

/* ------------------------------------------------------------ points (GL 1.4 3.3) */

int gl_point_atten(const struct gl_context *c)
{
    const GLfloat *a = c->st.point_atten;
    return a[0] != 1.0f || a[1] != 0.0f || a[2] != 0.0f;
}

/* GL_POINT_SIZE_MIN and _MAX each clamped to the implementation's range
 * (GL_POINT_SIZE_RANGE, caps.c: aliased and smooth alike): clamping a size
 * to [min, max] and then to the range is clamping it to these where min <=
 * max (3.3 leaves min > max undefined: max wins, as in the program, which
 * takes the larger of the size and lo, then the smaller of that and hi) */
void gl_point_range(const struct gl_context *c, GLfloat *lo, GLfloat *hi)
{
    const struct gl_limit *l = gl_caps_limit(GL_POINT_SIZE_RANGE);
    GLfloat r0 = l ? l->v[0] : 1.0f, r1 = l ? l->v[1] : 1.0f, a = c->st.point_min, b = c->st.point_max;
    *lo = a < r0 ? r0 : a > r1 ? r1 : a;
    *hi = b < r0 ? r0 : b > r1 ? r1 : b;
}

GLfloat gl_point_derived(const struct gl_context *c)
{
    GLfloat lo, hi, v = c->st.point_size;
    gl_point_range(c, &lo, &hi);
    if (v < lo) v = lo;
    if (v > hi) v = hi;
    return v;
}

void gl_ffmap_prim(struct gl_context *c, GLenum prim)
{
    u8 pts = 0;
    if (gl_point_atten(c))
        pts = prim == GL_POINTS ||
              (prim >= GL_TRIANGLES && (c->st.poly_front == GL_POINT || c->st.poly_back == GL_POINT));
    if (c->src_points == pts) return;
    c->src_points = pts;
    c->dirty |= GL_D_PROG;
}

void gl_ffmap_src(struct gl_context *c, u32 qmask)
{
    if (c->src_q == (u8)qmask) return;
    c->src_q = (u8)qmask;
    c->dirty |= GL_D_PROG;
}

/* The coordinates of the units that sample (2.10.4, 2.10.2): with a
 * generated component, a texture matrix that is not the identity, a q
 * that may not be 1, a cube map or a 3D texture (GL 1.2: r) the unit's
 * set has its four components;
 * the matrix multiplies all four (Direct3D's COUNT4); the coordinates are
 * divided by q per fragment (PROJECTED) where q may not be 1: a q in the
 * draw's coordinates (c->src_q), a generated q, a matrix that makes one (a
 * cube map's direction is not divided: the stage samples by (s, t, r)).
 * A unit sampling its cube map samples a cube (GL_ARB_texture_cube_map),
 * one sampling its 3D texture a THREE_D texture by (s, t, r) (divided by
 * q where projected); one that compares (GL 1.4 3.8.14) reads r as the
 * reference */
static void texcoords(const struct gl_context *c, struct ff_d3d_state *s)
{
    u32 u;
    for (u = 0; u < GL_TEX_UNITS; u++) {
        u32 gen, mat, proj;
        if (!c->unit_on[u]) continue;
        if (c->unit_cube[u]) s->tex_target[u] = IR_TEX_CUBE;
        else if (c->unit_3d[u]) s->tex_target[u] = IR_TEX_3D;
        gen = gen_mask(c, u);
        mat = (u32)gl_texmat_on(c, u);
        proj = ((c->src_q >> u) & 1) || (gen & 8u) || (mat && gl_texmat_projective(c, u));
        if (gen || mat || proj || c->unit_cube[u] || c->unit_3d[u] || c->unit_shadow[u]) s->decl_tc_dims[u] = 4;
        s->tss[u].ttff = (mat ? FF_D3DTTFF_COUNT4 : FF_D3DTTFF_DISABLE) | (proj ? FF_D3DTTFF_PROJECTED : 0u);
    }
}

/* ------------------------------------------------------------ the state block */

void gl_ffmap_state(const struct gl_context *c, struct ff_d3d_state *s)
{
    u32 u, last = 0, k;
    ff_state_init(s);
    s->lighting = 0;
    s->specular_enable = 0;
    /* GL_NORMALIZE (2.10.3) is the normal's, whatever reads it: the lights
     * or a sphere, reflection or normal map without lighting */
    s->normalize_normals = gl_on(c, GLC_NORMALIZE) ? 1u : 0u;
    if (gl_on(c, GLC_LIGHTING)) lighting(c, s);
    /* fog (3.10): table fog, the factor computed per pixel (GL allows
     * per vertex; GL_FOG_HINT is not followed, state.c), on the distance
     * gl_ffmap_keys gives the keys */
    s->fog_enable = gl_on(c, GLC_FOG) ? 1u : 0u;
    s->fog_table_mode = c->st.fog_mode == GL_LINEAR ? FF_D3DFOG_LINEAR
                      : c->st.fog_mode == GL_EXP2 ? FF_D3DFOG_EXP2 : FF_D3DFOG_EXP;
    s->fog_vertex_mode = FF_D3DFOG_NONE;
    /* user clip planes (2.11): CLIPDISTk = the eye-space position against
     * plane k (ffvs.c gen_clip; the planes in eye space, constants below) */
    s->clip_plane_enable = 0;
    for (k = 0; k < GL_CLIP_PLANES; k++)
        if ((c->st.en >> (GLC_CLIP_PLANE0 + k)) & 1) s->clip_plane_enable |= 1u << k;
    s->dither_enable = gl_on(c, GLC_DITHER) ? 1u : 0u;
    /* GL_FLAT: the pixel program takes its colours as flat inputs (keys.h ffps_key.flat) */
    s->shade_mode = c->st.shade_model == GL_FLAT ? FF_D3DSHADE_FLAT : FF_D3DSHADE_GOURAUD;
    s->rt_dither = c->dr && c->dr->d.color == GL_DRV_COLOR_B5G6R5 ? FFPS_DITHER_565 : FFPS_DITHER_NONE;
    /* transparency antialiasing's sharpened alpha (TaaVariant 3; hwstate.c gl_hw_taa_sharp) */
    s->a2c_width = c->taa_sharp & 0xffu;
    s->a2c_ref = (c->taa_sharp >> 8) & 0xffu;
    /* the texture units are the stages, unit u stage u with TEXCOORDu and
     * sampler u (3.8.10: each unit takes the previous one's result, the
     * first the fragment's colour, CURRENT in both cases). A unit that is
     * off before one that is on passes the colour on; the stages end
     * after the last unit that is on (D3D's DISABLE ends the cascade) */
    for (u = 0; u < GL_TEX_UNITS; u++)
        if (c->unit_on[u]) last = u + 1;
    for (u = 0; u < last; u++) {
        struct ff_tss *t = &s->tss[u];
        if (c->unit_on[u]) {
            s->tex_target[u] = IR_TEX_2D;
            if (c->env_mode[u] == GL_COMBINE || c->env_mode[u] == GL_COMBINE4_NV)
                gl_tex_combine_stage(c->env_mode[u], &c->comb[u], u, t);
            else
                gl_tex_env_stage(c->env_mode[u], c->unit_base[u], t);
            /* GL 1.4's depth compare: the lookup carries the reference
             * (keys.h ff_tss.shadow, taken from an OpenGL stage only; the
             * environment's operations are Direct3D's, which gl changes
             * nothing of) */
            if (c->unit_shadow[u]) {
                t->gl = 1;
                t->shadow = 1;
            }
        } else {
            t->colorop = t->alphaop = FF_D3DTOP_SELECTARG2;
            t->colorarg2 = t->alphaarg2 = FF_D3DTA_CURRENT;
        }
        t->texcoordindex = u;
    }
    if (last < FF_MAX_STAGES) {
        /* no texture after: the cascade ends here (no unit at all: the
         * pixel is the primary colour) */
        s->tss[last].colorop = FF_D3DTOP_DISABLE;
        s->tss[last].alphaop = FF_D3DTOP_DISABLE;
    }
    /* the colour and the normal are always there (an array, the immediate
     * layout or the current value); the keys read the normal only where
     * lights or a coordinate generation need it */
    s->decl = FF_DECL_DIFFUSE | FF_DECL_NORMAL;
    /* GL 1.4's colour sum without lighting (3.9, D4): the secondary colour
     * is the declaration's COLOR1 and the pixel program adds it (with
     * lighting the lit secondary colour above, never the vertex's) */
    if (scolor_read(c)) {
        s->decl |= FF_DECL_SPECULAR;
        s->specular_enable = 1;
    }
    for (u = 0; u < GL_TEX_UNITS; u++) s->decl_tc_dims[u] = 2;
    texcoords(c, s);
    /* GL 1.4's attenuated points (3.3, D3): the generators' size with scale */
    s->draw_points = c->src_points ? 1u : 0u;
    s->point_scale_enable = c->src_points ? 1u : 0u;
    s->vs_is_ff = 1;
    s->ps_is_ff = 1;
}

/* GL_FOG_COORDINATE_SOURCE and GL_FOG_DISTANCE_MODE_NV -> keys.h
 * FF_FOGDIST_*: the fog coordinate whatever the distance mode (GL 1.4
 * 3.10; the extension's mode is the fragment depth's) */
static u32 fog_distance(GLenum src, GLenum m)
{
    if (src == GL_FOG_COORDINATE) return FF_FOGDIST_COORD;
    if (m == GL_EYE_RADIAL_NV) return FF_FOGDIST_EYE_RADIAL;
    if (m == GL_EYE_PLANE) return FF_FOGDIST_EYE_PLANE;
    return FF_FOGDIST_EYE_PLANE_ABS;
}

void gl_ffmap_keys(const struct gl_context *c, struct ffvs_key *vk, struct ffps_key *pk)
{
    struct ff_d3d_state s;
    struct ff_gl_vertex g;
    gl_ffmap_state(c, &s);
    ff_build_keys(&s, vk, pk, NULL);
    ff_fog_distance(vk, pk, fog_distance(c->st.fog_src, c->st.fog_dist));
    /* OpenGL's lighting rules, GL 1.1's single colour unless GL 1.2's
     * separate specular colour is chosen, both faces under
     * GL_LIGHT_MODEL_TWO_SIDE, the position's w, the generated components
     * of the units that sample */
    memset(&g, 0, sizeof g);
    g.light = FFVS_GLL_MODEL;
    if (c->st.light_color_control != GL_SEPARATE_SPECULAR_COLOR) g.light |= FFVS_GLL_SUMSPEC;
    if (s.lighting && c->st.lm_two) {
        g.light |= FFVS_GLL_TWOSIDE;
        g.back = back_face(c);
    }
    g.pos_w = 1;
    {
        u32 u, k;
        for (u = 0; u < GL_TEX_UNITS; u++) {
            u32 gen = gen_mask(c, u);
            if (!c->unit_on[u]) continue;
            for (k = 0; k < 4; k++)
                if ((gen >> k) & 1) g.texgen[u][k] = glgen_of(c->st.gen_mode[u][k]);
        }
    }
    ff_gl_vertex(&s, &g, vk, pk);
    /* GL 1.2's separate specular colour (2.13.1, 3.9): the vertex program
     * writes the specular term into COLOR1 (BCOLOR1) and the pixel
     * program adds it after the texture stages, before fog (ffps.c
     * specular_add, RGB only: the secondary alpha is 0). ff_build_keys
     * asks for the sum where the front face has a specular term; a back
     * face's term alone asks for it too. Without lighting the secondary
     * colour is the vertex's, added under GL 1.4's GL_COLOR_SUM
     * (gl_ffmap_state) */
    if (pk && s.lighting && !(g.light & FFVS_GLL_SUMSPEC) && (g.light & FFVS_GLL_TWOSIDE) && (g.back & FFVS_GLB_SPEC))
        pk->specular_add = 1;
}

/* row j of a GL matrix: the generators' column j */
static void rows(GLfloat (*k)[4], const struct gl_mat *m)
{
    u32 j;
    for (j = 0; j < 4; j++) {
        k[j][0] = m->m[j];
        k[j][1] = m->m[4 + j];
        k[j][2] = m->m[8 + j];
        k[j][3] = m->m[12 + j];
    }
}

/* k[i] = (a, b, c, d) where i is below nvec */
static void put4(GLfloat (*k)[4], u32 nvec, u32 i, GLfloat a, GLfloat b, GLfloat c, GLfloat d)
{
    if (i >= nvec) return;
    k[i][0] = a;
    k[i][1] = b;
    k[i][2] = c;
    k[i][3] = d;
}

static void putv(GLfloat (*k)[4], u32 nvec, u32 i, const GLfloat *v, GLfloat f)
{
    put4(k, nvec, i, v[0] * f, v[1] * f, v[2] * f, v[3] * f);
}

static void unit3(GLfloat *v)
{
    GLfloat l = gl_sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l > 0.0f) {
        v[0] /= l;
        v[1] /= l;
        v[2] /= l;
    }
}

/* The normal matrix (2.10.3): n' = n M_u^-1 as a row vector, M_u the
 * modelview's upper-left 3x3; the generators compute n'.c = dp3(n,
 * c[base + c]), so c[base + c] is column c of M_u^-1. A singular M_u
 * gives zero normals. GL_EXT_rescale_normal (GL 1.2 2.10.3): with rescale
 * the matrix is multiplied by f = 1 / sqrt(m31^2 + m32^2 + m33^2), m3j the
 * third row of M_u^-1, which makes unit normals unit again under a
 * modelview that scales every axis alike; the same programs, other
 * constants */
static void normal_matrix(const struct gl_mat *mv, GLfloat (*k)[4], u32 nvec, u32 base, int rescale)
{
    double a[3][3], inv[3][3], det;
    u32 r, cc;
    for (r = 0; r < 3; r++)
        for (cc = 0; cc < 3; cc++) a[r][cc] = mv->m[cc * 4 + r];
    inv[0][0] = a[1][1] * a[2][2] - a[1][2] * a[2][1];
    inv[0][1] = a[0][2] * a[2][1] - a[0][1] * a[2][2];
    inv[0][2] = a[0][1] * a[1][2] - a[0][2] * a[1][1];
    inv[1][0] = a[1][2] * a[2][0] - a[1][0] * a[2][2];
    inv[1][1] = a[0][0] * a[2][2] - a[0][2] * a[2][0];
    inv[1][2] = a[0][2] * a[1][0] - a[0][0] * a[1][2];
    inv[2][0] = a[1][0] * a[2][1] - a[1][1] * a[2][0];
    inv[2][1] = a[0][1] * a[2][0] - a[0][0] * a[2][1];
    inv[2][2] = a[0][0] * a[1][1] - a[0][1] * a[1][0];
    det = a[0][0] * inv[0][0] + a[0][1] * inv[1][0] + a[0][2] * inv[2][0];
    det = det != 0.0 ? 1.0 / det : 0.0;
    if (rescale) {
        double q = (inv[2][0] * inv[2][0] + inv[2][1] * inv[2][1] + inv[2][2] * inv[2][2]) * det * det;
        if (q > 0.0) det /= (double)gl_sqrtf((GLfloat)q);
    }
    for (cc = 0; cc < 3; cc++)
        put4(k, nvec, base + cc, (GLfloat)(inv[0][cc] * det), (GLfloat)(inv[1][cc] * det), (GLfloat)(inv[2][cc] * det),
             0.0f);
}

/* The lights (ffconst.h FFVS_C_LIGHT, OpenGL's): a directional light's
 * direction to it, normalize(position); a point or spot light's position;
 * a spot light's -normalize(direction) and (cos(cutoff), 0, exponent, 0);
 * the attenuations. A directional light with a cutoff has the same spot
 * factor at every vertex (Mesa: rho = -VP . s, VP its normalised
 * position): it scales its colours here */
static void light_constants(const struct gl_context *c, GLfloat (*k)[4], u32 nvec)
{
    u8 idx[GL_LIGHTS];
    u32 type[GL_LIGHTS], n = lights_sorted(c, idx, type), i;
    const struct gl_material *m = &c->st.mat[0];
    putv(k, nvec, FFVS_C_AMBIENT, c->st.lm_ambient, 1.0f);
    putv(k, nvec, FFVS_C_MAT_DIFFUSE, m->diffuse, 1.0f);
    putv(k, nvec, FFVS_C_MAT_AMBIENT, m->ambient, 1.0f);
    putv(k, nvec, FFVS_C_MAT_SPECULAR, m->specular, 1.0f);
    putv(k, nvec, FFVS_C_MAT_EMISSIVE, m->emission, 1.0f);
    put4(k, nvec, FFVS_C_MAT_POWER, m->shininess, 0.0f, 0.0f, 0.0f);
    m = &c->st.mat[1];                  /* the back material (FFVS_GLL_TWOSIDE) */
    putv(k, nvec, FFVS_C_BACK_DIFFUSE, m->diffuse, 1.0f);
    putv(k, nvec, FFVS_C_BACK_AMBIENT, m->ambient, 1.0f);
    putv(k, nvec, FFVS_C_BACK_SPECULAR, m->specular, 1.0f);
    putv(k, nvec, FFVS_C_BACK_EMISSIVE, m->emission, 1.0f);
    put4(k, nvec, FFVS_C_BACK_POWER, m->shininess, 0.0f, 0.0f, 0.0f);
    for (i = 0; i < n; i++) {
        const struct gl_light *l = &c->st.light[idx[i]];
        u32 b = (u32)FFVS_C_LIGHT((s32)i);
        GLfloat f = 1.0f, p[3], d[3], sn, cs;
        p[0] = l->pos[0];
        p[1] = l->pos[1];
        p[2] = l->pos[2];
        d[0] = l->dir[0];
        d[1] = l->dir[1];
        d[2] = l->dir[2];
        unit3(d);
        gl_sincos(l->cutoff * (3.14159265358979323846f / 180.0f), &sn, &cs);
        if (type[i] == FF_D3DLIGHT_DIRECTIONAL) {
            unit3(p);
            if (l->cutoff != 180.0f) {
                GLfloat rho = -(p[0] * d[0] + p[1] * d[1] + p[2] * d[2]);
                f = rho > cs ? gl_powf(rho, l->exponent) : 0.0f;
            }
            put4(k, nvec, b + 4, p[0], p[1], p[2], 0.0f);
        } else {
            put4(k, nvec, b + 3, p[0] / l->pos[3], p[1] / l->pos[3], p[2] / l->pos[3], 1.0f);
            if (type[i] == FF_D3DLIGHT_SPOT) {
                put4(k, nvec, b + 4, -d[0], -d[1], -d[2], 0.0f);
                put4(k, nvec, b + 6, cs, 0.0f, l->exponent, 0.0f);
            }
            put4(k, nvec, b + 5, 0.0f, l->att[0], l->att[1], l->att[2]);
        }
        putv(k, nvec, b + 0, l->diffuse, f);
        putv(k, nvec, b + 1, l->specular, f);
        putv(k, nvec, b + 2, l->ambient, f);
    }
}

void gl_ffmap_vs_constants(const struct gl_context *c, GLfloat (*k)[4], u32 nvec)
{
    const struct gl_mat *mv = &c->mv[c->mv_n - 1];
    memset(k, 0, nvec * sizeof k[0]);
    if (nvec > FFVS_C_PROJ + 3) rows(&k[FFVS_C_PROJ], &c->proj[c->proj_n - 1]);
    if (nvec > (u32)FFVS_C_WV(0) + 3) rows(&k[FFVS_C_WV(0)], mv);
    normal_matrix(mv, k, nvec, (u32)FFVS_C_WV(0) + 4, gl_on(c, GLC_RESCALE_NORMAL));
    /* the clip planes in eye coordinates, as glClipPlane kept them (the
     * generators' view space is GL's eye space: world-view = modelview) */
    {
        u32 i;
        for (i = 0; i < GL_CLIP_PLANES && (u32)FFVS_C_CLIPPLANE + i < nvec; i++)
            memcpy(k[FFVS_C_CLIPPLANE + i], c->st.clip[i], sizeof k[0]);
    }
    if (gl_on(c, GLC_LIGHTING)) light_constants(c, k, nvec);
    /* each unit's texture matrix (its rows, as the modelview's) and the
     * planes of its generated components (ffconst.h FFVS_C_TEXGEN) */
    {
        u32 u, j;
        for (u = 0; u < GL_TEX_UNITS; u++) {
            const GLfloat *m = c->tex[u][c->tex_n[u] - 1].m;
            for (j = 0; j < 4; j++) put4(k, nvec, (u32)FFVS_C_TEXMAT((s32)u) + j, m[j], m[4 + j], m[8 + j], m[12 + j]);
            for (j = 0; j < 4; j++) {
                const GLfloat *p = c->st.gen_mode[u][j] == GL_OBJECT_LINEAR ? c->st.gen_obj[u][j] : c->st.gen_eye[u][j];
                put4(k, nvec, (u32)FFVS_C_TEXGEN((s32)u) + j, p[0], p[1], p[2], p[3]);
            }
        }
    }
    /* the points' (ffconst.h; read by an attenuating program only, D3):
     * (size, lo, hi), the attenuation with the viewport-height constant 1 */
    {
        GLfloat lo, hi;
        gl_point_range(c, &lo, &hi);
        put4(k, nvec, FFVS_C_POINT, c->st.point_size, lo, hi, 0.0f);
        put4(k, nvec, FFVS_C_POINTSCALE, c->st.point_atten[0], c->st.point_atten[1], c->st.point_atten[2], 1.0f);
    }
}

void gl_ffmap_ps_constants(const struct gl_context *c, GLfloat (*k)[4], u32 nvec)
{
    const struct gl_state *st = &c->st;
    u32 u;
    memset(k, 0, nvec * sizeof k[0]);
    /* fog (ffconst.h): the colour, (end, 1 / (end - start), density);
     * start == end gives f = 0, everything fogged, as Mesa's (its linear
     * factor is 0 * z + 0 then; GL leaves the division open) */
    if (nvec > FFPS_C_FOG) {
        k[FFPS_C_FOGCOLOR][0] = st->fog_color[0];
        k[FFPS_C_FOGCOLOR][1] = st->fog_color[1];
        k[FFPS_C_FOGCOLOR][2] = st->fog_color[2];
        k[FFPS_C_FOG][0] = st->fog_end != st->fog_start ? st->fog_end : 0.0f;
        k[FFPS_C_FOG][1] = st->fog_end != st->fog_start ? 1.0f / (st->fog_end - st->fog_start) : 0.0f;
        k[FFPS_C_FOG][2] = st->fog_density;
    }
    for (u = 0; u < GL_TEX_UNITS && (u32)FFPS_C_TSSCONST(u) < nvec; u++)
        memcpy(k[FFPS_C_TSSCONST(u)], c->env_color[u], sizeof k[0]);   /* GL_TEXTURE_ENV_COLOR */
}
