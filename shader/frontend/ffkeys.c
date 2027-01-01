/* SPDX-License-Identifier: MIT */
/*
 * ffkeys.c - D3D state block -> fixed-function keys (keys.h, design.md
 * "Keys").
 *
 * Canonicalisation follows what D3D does with the state, so that every
 * state that draws the same thing gives the same key:
 *   - the texture cascade ends at the first COLOROP == DISABLE (DX6 rule);
 *     everything after it is zero;
 *   - arguments an op does not read are zero; DOTPRODUCT3 as colour op
 *     also replaces the alpha op (Wine utils.c wined3d_ffp_get_fs_settings,
 *     matching Windows);
 *   - an op that reads D3DTA_TEXTURE on a stage without a texture becomes
 *     SELECTARG1(CURRENT) (Wine utils.c is_invalid_op);
 *   - material sources are validated against the declaration
 *     (D3DMCS_COLOR1 without a diffuse colour falls back to the material,
 *     Wine wined3d_private.h validate_material_colour_source; checked by
 *     Wine d3d9 visual.c test_color_vertex results from Windows);
 *   - lights are counted per type (the sum is order independent);
 *   - fog follows the FOGTABLEMODE / FOGVERTEXMODE / XYZRHW rules measured
 *     on Windows in Wine d3d9 visual.c test_fog / fog_test.
 * Portable C99 subset (CLAUDE.md rule 2).
 */
#include "shader.h"
#include "frontend/keys.h"
#include "ir/ir.h"
#include <string.h>

void ff_state_init(struct ff_d3d_state *s)
{
    u32 i;
    memset(s, 0, sizeof *s);
    /* D3D defaults (D3D9 docs; Wine stateblock.c init_default_render_states) */
    s->lighting = 1;
    s->local_viewer = 1;
    s->color_vertex = 1;
    s->diffuse_src = FF_D3DMCS_COLOR1;
    s->specular_src = FF_D3DMCS_COLOR2;
    s->ambient_src = FF_D3DMCS_MATERIAL;
    s->emissive_src = FF_D3DMCS_MATERIAL;
    s->shade_mode = FF_D3DSHADE_GOURAUD;
    for (i = 0; i < FF_MAX_STAGES; i++) {
        struct ff_tss *t = &s->tss[i];
        t->colorop = i ? FF_D3DTOP_DISABLE : FF_D3DTOP_MODULATE;
        t->alphaop = i ? FF_D3DTOP_DISABLE : FF_D3DTOP_SELECTARG1;
        t->colorarg1 = t->alphaarg1 = FF_D3DTA_TEXTURE;
        t->colorarg2 = t->alphaarg2 = FF_D3DTA_CURRENT;
        t->colorarg0 = t->alphaarg0 = FF_D3DTA_CURRENT;
        t->resultarg = FF_D3DTA_CURRENT;
        t->texcoordindex = i;
        t->ttff = FF_D3DTTFF_DISABLE;
    }
    s->vs_is_ff = 1;
    s->ps_is_ff = 1;
}

void ff_state_set_rs(struct ff_d3d_state *s, u32 rs, u32 v)
{
    switch (rs) {
    case FF_D3DRS_LIGHTING:                s->lighting = v; break;
    case FF_D3DRS_SPECULARENABLE:          s->specular_enable = v; break;
    case FF_D3DRS_LOCALVIEWER:             s->local_viewer = v; break;
    case FF_D3DRS_NORMALIZENORMALS:        s->normalize_normals = v; break;
    case FF_D3DRS_COLORVERTEX:             s->color_vertex = v; break;
    case FF_D3DRS_DIFFUSEMATERIALSOURCE:   s->diffuse_src = v; break;
    case FF_D3DRS_SPECULARMATERIALSOURCE:  s->specular_src = v; break;
    case FF_D3DRS_AMBIENTMATERIALSOURCE:   s->ambient_src = v; break;
    case FF_D3DRS_EMISSIVEMATERIALSOURCE:  s->emissive_src = v; break;
    case FF_D3DRS_VERTEXBLEND:             s->vertex_blend = v; break;
    case FF_D3DRS_INDEXEDVERTEXBLENDENABLE: s->indexed_blend = v; break;
    case FF_D3DRS_FOGENABLE:               s->fog_enable = v; break;
    case FF_D3DRS_FOGTABLEMODE:            s->fog_table_mode = v; break;
    case FF_D3DRS_FOGVERTEXMODE:           s->fog_vertex_mode = v; break;
    case FF_D3DRS_RANGEFOGENABLE:          s->range_fog = v; break;
    case FF_D3DRS_POINTSCALEENABLE:        s->point_scale_enable = v; break;
    case FF_D3DRS_CLIPPLANEENABLE:         s->clip_plane_enable = v; break;
    case FF_D3DRS_DITHERENABLE:            s->dither_enable = v; break;
    case FF_D3DRS_SHADEMODE:               s->shade_mode = v; break;
    case FF_D3DRS_COLORKEYENABLE:          s->colorkey_enable = v; break;
    default: break;                        /* constant-only or hardware state */
    }
}

void ff_state_set_tss(struct ff_d3d_state *s, u32 stage, u32 tss, u32 v)
{
    struct ff_tss *t;
    if (stage >= FF_MAX_STAGES) return;
    t = &s->tss[stage];
    switch (tss) {
    case FF_D3DTSS_COLOROP:   t->colorop = v; break;
    case FF_D3DTSS_COLORARG0: t->colorarg0 = v; break;
    case FF_D3DTSS_COLORARG1: t->colorarg1 = v; break;
    case FF_D3DTSS_COLORARG2: t->colorarg2 = v; break;
    case FF_D3DTSS_ALPHAOP:   t->alphaop = v; break;
    case FF_D3DTSS_ALPHAARG0: t->alphaarg0 = v; break;
    case FF_D3DTSS_ALPHAARG1: t->alphaarg1 = v; break;
    case FF_D3DTSS_ALPHAARG2: t->alphaarg2 = v; break;
    case FF_D3DTSS_RESULTARG: t->resultarg = v; break;
    case FF_D3DTSS_TEXCOORDINDEX: t->texcoordindex = v; break;
    case FF_D3DTSS_TEXTURETRANSFORMFLAGS: t->ttff = v; break;
    default: break;
    }
}

u32 ff_key_hash(const void *key, u32 size)
{
    const u8 *p = (const u8 *)key;
    u32 h = 2166136261u, i;
    for (i = 0; i < size; i++) { h ^= p[i]; h *= 16777619u; }
    return h;
}

/* which of arg0/1/2 a D3DTOP reads (Wine utils.c args[] table, D3D9 docs) */
#define A1 1u
#define A2 2u
#define A0 4u
#define A3 8u       /* OpenGL's fourth (FF_TOP_GL_ADD4) */
static u32 op_args(u32 op)
{
    switch (op) {
    case FF_TOP_GL_ADD4: case FF_TOP_GL_ADD4SIGNED: return A0 | A1 | A2 | A3;
    case FF_TOP_GL_DOT3RGB: return A1 | A2;
    case FF_D3DTOP_SELECTARG1: return A1;
    case FF_D3DTOP_SELECTARG2: return A2;
    case FF_D3DTOP_MULTIPLYADD: case FF_D3DTOP_LERP: return A0 | A1 | A2;
    default:
        return (op >= FF_D3DTOP_MODULATE && op <= FF_D3DTOP_LERP) ? (A1 | A2) : 0;
    }
}

/* gl: the stage is OpenGL's (ff_tss.gl): its operations beyond Direct3D's too */
static int op_valid(u32 op, int gl) { return op >= FF_D3DTOP_DISABLE && op <= (gl ? (u32)FF_TOP_LAST : (u32)FF_D3DTOP_LERP); }

/* reads this stage's texture without naming D3DTA_TEXTURE */
static int op_implicit_tex(u32 op)
{
    return op == FF_D3DTOP_BLENDTEXTUREALPHA || op == FF_D3DTOP_BLENDTEXTUREALPHAPM ||
           op == FF_D3DTOP_BUMPENVMAP || op == FF_D3DTOP_BUMPENVMAPLUMINANCE;
}

static u8 canon_arg(u32 a, int gl)
{
    u32 sel = a & FF_D3DTA_SELECTMASK;
    if (sel > FF_D3DTA_CONSTANT && !gl) sel = FF_D3DTA_CURRENT;     /* an OpenGL stage: FF_TA_GL_* too */
    return (u8)(sel | (a & (FF_D3DTA_COMPLEMENT | FF_D3DTA_ALPHAREPLICATE)));
}

static int reads_texture(u32 op, u8 a0, u8 a1, u8 a2, u8 a3)
{
    u32 m = op_args(op);
    if (op_implicit_tex(op)) return 1;
    return ((m & A3) && (a3 & FF_D3DTA_SELECTMASK) == FF_D3DTA_TEXTURE) ||
           ((m & A0) && (a0 & FF_D3DTA_SELECTMASK) == FF_D3DTA_TEXTURE) ||
           ((m & A1) && (a1 & FF_D3DTA_SELECTMASK) == FF_D3DTA_TEXTURE) ||
           ((m & A2) && (a2 & FF_D3DTA_SELECTMASK) == FF_D3DTA_TEXTURE);
}

/* does ff_tss.colorshift / alphashift apply to this (canonical) operation */
static int op_shifts(u32 op)
{
    return op >= FF_D3DTOP_SELECTARG1 && op != FF_D3DTOP_MODULATE2X && op != FF_D3DTOP_MODULATE4X &&
           op != FF_D3DTOP_ADDSIGNED2X && op != FF_D3DTOP_BUMPENVMAP && op != FF_D3DTOP_BUMPENVMAPLUMINANCE;
}

/* one colour or alpha op with its arguments, canonicalised */
static void canon_op(u32 op, const u32 *r, int gl, int has_tex, u8 *o, u8 *a0, u8 *a1, u8 *a2, u8 *a3)
{
    u32 m;
    if (!op_valid(op, gl)) op = FF_D3DTOP_DISABLE;
    m = op_args(op);
    *a0 = (m & A0) ? canon_arg(r[0], gl) : 0;
    *a1 = (m & A1) ? canon_arg(r[1], gl) : 0;
    *a2 = (m & A2) ? canon_arg(r[2], gl) : 0;
    *a3 = (m & A3) ? canon_arg(r[3], gl) : 0;
    if (op != FF_D3DTOP_DISABLE && !has_tex && reads_texture(op, *a0, *a1, *a2, *a3)) {
        op = FF_D3DTOP_SELECTARG1;
        *a0 = 0; *a1 = FF_D3DTA_CURRENT; *a2 = 0; *a3 = 0;
    }
    *o = (u8)op;
}

static void build_ps(const struct ff_d3d_state *s, struct ffps_key *k)
{
    u32 i, n;
    memset(k, 0, sizeof *k);
    k->version = FF_KEY_VERSION;
    for (n = 0; n < FF_MAX_STAGES; n++) {
        const struct ff_tss *t = &s->tss[n];
        struct ffps_stage *st = &k->st[n];
        int has_tex = s->tex_target[n] != IR_TEX_NONE, gl = t->gl != 0;
        u32 r[4];
        if (!op_valid(t->colorop, gl) || t->colorop == FF_D3DTOP_DISABLE) break;
        r[0] = t->colorarg0; r[1] = t->colorarg1; r[2] = t->colorarg2; r[3] = t->colorarg3;
        canon_op(t->colorop, r, gl, has_tex, &st->cop, &st->carg0, &st->carg1, &st->carg2, &st->carg3);
        if (st->cop == FF_D3DTOP_DOTPRODUCT3) {
            st->aop = st->cop; st->aarg0 = st->carg0; st->aarg1 = st->carg1; st->aarg2 = st->carg2;
        } else if (st->cop == FF_D3DTOP_BUMPENVMAP || st->cop == FF_D3DTOP_BUMPENVMAPLUMINANCE) {
            /* the bump stage only feeds the next stage's coordinates; colour and
             * alpha pass through (Wine glsl_shader.c generate_ffp_fragment_shader) */
            st->carg0 = st->carg1 = st->carg2 = 0;
        } else {
            u32 aop = t->alphaop;
            /* bump and premodulate are not alpha operations: alpha unchanged
             * (checked before the missing-texture rule, which would turn them
             * into SELECTARG1) */
            if (aop == FF_D3DTOP_BUMPENVMAP || aop == FF_D3DTOP_BUMPENVMAPLUMINANCE || aop == FF_D3DTOP_PREMODULATE)
                aop = FF_D3DTOP_DISABLE;
            r[0] = t->alphaarg0; r[1] = t->alphaarg1; r[2] = t->alphaarg2; r[3] = t->alphaarg3;
            canon_op(aop, r, gl, has_tex, &st->aop, &st->aarg0, &st->aarg1, &st->aarg2, &st->aarg3);
            if (st->aop == FF_D3DTOP_DISABLE) st->aop = 0;
            if (st->aop == FF_TOP_GL_DOT3RGB) st->aop = FF_D3DTOP_DOTPRODUCT3;    /* the same alpha (keys.h) */
        }
        if (!st->aop) st->aarg0 = st->aarg1 = st->aarg2 = st->aarg3 = 0;
        /* OpenGL's scale (keys.h): of an operation that has a result and
         * no scale of its own; DOTPRODUCT3's alpha, the colour operation's
         * result, the colour's on a Direct3D stage and GL_ALPHA_SCALE on an
         * OpenGL one (GL_DOT3_RGBA, GL 1.3 3.8.12) */
        if (op_shifts(st->cop)) st->cshift = (u8)(t->colorshift > 2 ? 2 : t->colorshift);
        if (st->cop == FF_D3DTOP_DOTPRODUCT3 && !gl) st->ashift = st->cshift;
        else if (op_shifts(st->aop)) st->ashift = (u8)(t->alphashift > 2 ? 2 : t->alphashift);
        st->result_temp = (t->resultarg & FF_D3DTA_SELECTMASK) == FF_D3DTA_TEMP;
        if (has_tex && (reads_texture(st->cop, st->carg0, st->carg1, st->carg2, st->carg3) ||
                        (st->aop && reads_texture(st->aop, st->aarg0, st->aarg1, st->aarg2, st->aarg3))))
            st->tex = s->tex_target[n];
    }
    k->nstages = (u8)n;
    /* an OpenGL stage's argument that names another stage's texture
     * (FF_TA_GL_TEX0 + j): stage j samples for it */
    for (i = 0; i < n; i++) {
        const struct ffps_stage *st = &k->st[i];
        u8 a[8];
        u32 m = op_args(st->cop) | (st->aop ? op_args(st->aop) << 4 : 0), j;
        a[0] = st->carg1; a[1] = st->carg2; a[2] = st->carg0; a[3] = st->carg3;     /* A1, A2, A0, A3 */
        a[4] = st->aarg1; a[5] = st->aarg2; a[6] = st->aarg0; a[7] = st->aarg3;
        if (!s->tss[i].gl) continue;
        for (j = 0; j < 8; j++) {
            u32 sel = a[j] & FF_D3DTA_SELECTMASK;
            if (((m >> j) & 1) && sel >= FF_TA_GL_TEX0 && sel - FF_TA_GL_TEX0 < n &&
                s->tex_target[sel - FF_TA_GL_TEX0] != IR_TEX_NONE)
                k->st[sel - FF_TA_GL_TEX0].tex = s->tex_target[sel - FF_TA_GL_TEX0];
        }
    }
    for (i = 0; i < n; i++) {
        struct ffps_stage *st = &k->st[i];
        /* PREMODULATE reads the next stage's texture (design.md
         * "Interpretations") */
        if (st->cop == FF_D3DTOP_PREMODULATE && i + 1 < n && s->tex_target[i + 1] != IR_TEX_NONE)
            k->st[i + 1].tex = s->tex_target[i + 1];
    }
    /* colour keying (D3DRS_COLORKEYENABLE): stage 0's texture only, and
     * sampled for it even when no argument reads it, while stage 0 is
     * enabled (Wine utils.c wined3d_ffp_get_fs_settings, glsl_shader.c's
     * tex_map; design.md "Colour keying") */
    if (s->colorkey_enable && s->tex_ckey && n > 0 && s->tex_target[0] != IR_TEX_NONE) {
        k->ckey = 1;
        k->st[0].tex = s->tex_target[0];
    }
    for (i = 0; i < n; i++) {
        struct ffps_stage *st = &k->st[i];
        if (i > 0 && st->tex) {
            u32 pop = k->st[i - 1].cop;
            if (pop == FF_D3DTOP_BUMPENVMAP) st->bump = FFPS_BUMP_ENV;
            if (pop == FF_D3DTOP_BUMPENVMAPLUMINANCE) st->bump = FFPS_BUMP_LUM;
        }
        st->proj = st->tex && st->tex != IR_TEX_CUBE && (s->tss[i].ttff & FF_D3DTTFF_PROJECTED) ? 1 : 0;
        /* OpenGL's depth compare (keys.h): an OpenGL stage that samples a
         * 2D texture (its 1D ones are 2D) and is not bumped */
        st->shadow = s->tss[i].gl && s->tss[i].shadow && st->tex == IR_TEX_2D && !st->bump ? 1 : 0;
    }
    k->specular_add = s->specular_enable ? 1 : 0;
    k->fog = (u8)ff_fog_mode(s);
    k->fog_pos = (u8)(k->fog >= FFPS_FOG_LINEAR && !s->vs_is_ff);
    k->dither = (u8)ff_dither_mode(s);
    k->dblend = (u8)ff_dblend_mode(s);
    k->flat = (u8)ff_flat_mode(s);
    /* transparency antialiasing's sharpened alpha (a2c.c), as the caller decided */
    if (s->a2c_width) {
        k->a2c = (u8)(s->a2c_width > SH_PS_A2C_DERIV ? SH_PS_A2C_DERIV : s->a2c_width);
        k->a2c_ref = (u8)(s->a2c_ref > 255 ? 255 : s->a2c_ref);
    }
}

u32 ff_flat_mode(const struct ff_d3d_state *s)
{
    return s->shade_mode == FF_D3DSHADE_FLAT ? 1u : 0u;
}

u32 ff_dither_mode(const struct ff_d3d_state *s)
{
    if (!s->dither_enable || s->rt_dither > FFPS_DITHER_444) return FFPS_DITHER_NONE;
    return s->rt_dither;
}

u32 ff_dblend_mode(const struct ff_d3d_state *s)
{
    if (ff_dither_mode(s) == FFPS_DITHER_NONE || s->rt_dblend > FFPS_DBLEND_SRCALPHA) return FFPS_DBLEND_NONE;
    return s->rt_dblend;
}

/* The fog stage of the pixel program (fixed-function or an application's
 * ps 1.x: the same D3D stage). Table mode wins; the depth comes from the
 * FF vertex program's FOG0, or behind an application vertex shader from
 * the fragment position (ffps key fog_pos / sh_parse_opts.ps_fog). Vertex
 * fog: the factor in FOG0 (FF vertex program, or oFog); a vertex shader
 * writing oD1 but not oFog supplies the specular alpha (Wine glsl_shader.c
 * shader_glsl_generate_vs_epilogue), one writing neither leaves FOG0 at 0:
 * fully fogged (Windows, Wine d3d8 visual.c fog_with_shader_test vs
 * without oFog + vertex fog). */
u32 ff_fog_mode(const struct ff_d3d_state *s)
{
    if (!s->fog_enable) return FFPS_FOG_NONE;
    if (s->fog_table_mode == FF_D3DFOG_LINEAR) return FFPS_FOG_LINEAR;
    if (s->fog_table_mode == FF_D3DFOG_EXP) return FFPS_FOG_EXP;
    if (s->fog_table_mode == FF_D3DFOG_EXP2) return FFPS_FOG_EXP2;
    if (s->vs_is_ff || s->vs_writes_fog || !s->vs_writes_specular) return FFPS_FOG_FACTOR;
    return FFPS_FOG_SPECALPHA;
}

/* OpenGL's table fog on its eye distance (keys.h): the vertex program
 * passes the signed eye z or the radial distance, the pixel program takes
 * |z| per fragment for EYE_PLANE_ABSOLUTE (Mesa ffvertex_prog.c build_fog
 * and st_nir_lower_fog: an absolute value per vertex would fog a primitive
 * crossing the eye plane by the interpolation of |z|, Mesa issue 15407);
 * GL 1.4's fog coordinate: the vertex program passes the vertex's own
 * coordinate and the pixel program takes it as it is (3.10: "c is the
 * interpolated value of the fog coordinate"; Mesa ffvertex_prog.c
 * build_fog's FDM_FROM_ARRAY, which st_nir_lower_fog takes without the
 * absolute value) */
void ff_fog_distance(struct ffvs_key *vk, struct ffps_key *pk, u32 mode)
{
    if (mode == FF_FOGDIST_D3D || mode > FF_FOGDIST_COORD) return;
    if (vk && (vk->fog != FFVS_FOG_DEPTH || vk->xyzrhw)) return;
    if (vk)
        vk->fog_eye = (u8)(mode == FF_FOGDIST_EYE_RADIAL ? FFVS_FOGEYE_RADIAL
                           : mode == FF_FOGDIST_COORD ? FFVS_FOGEYE_COORD : FFVS_FOGEYE_Z);
    if (pk && pk->fog >= FFPS_FOG_LINEAR && pk->fog <= FFPS_FOG_EXP2 && !pk->fog_pos)
        pk->fog_abs = (u8)(mode == FF_FOGDIST_EYE_PLANE_ABS);
}

/* the components an OpenGL mode may generate (GL 1.1 2.10.4: SPHERE_MAP s
 * and t; ARB_texture_cube_map: REFLECTION_MAP and NORMAL_MAP s, t and r) */
static int glgen_ok(u32 mode, u32 c)
{
    if (mode == FFVS_GLGEN_SPHERE) return c < 2;
    if (mode == FFVS_GLGEN_REFLECTION || mode == FFVS_GLGEN_NORMAL) return c < 3;
    return mode <= FFVS_GLGEN_EYE;
}

/* OpenGL's vertex rules (keys.h ff_gl_vertex; GL 1.1 sections 2.10.4 and
 * 2.13.1, Mesa ffvertex_prog.c build_lighting, build_texture_transform):
 * the lighting rules only where the vertex program lights, GL 1.1's
 * single colour sums the specular term into the primary colour, so the
 * pixel program has none to add; the coordinate generation of the stages
 * the program writes (passthru ones), with the normal where a mode reads it */
void ff_gl_vertex(const struct ff_d3d_state *s, const struct ff_gl_vertex *g, struct ffvs_key *vk,
                  struct ffps_key *pk)
{
    int ffv = !(s->decl & FF_DECL_XYZRHW) && s->vs_is_ff;
    u8 light = (u8)(g->light & FFVS_GLL_ALL);
    u32 i, c, need_normal = 0;
    if (!ffv) return;
    if (!(light & FFVS_GLL_MODEL)) light &= (u8)~FFVS_GLL_TWOSIDE;
    if (s->lighting) {
        if (vk) vk->gl_light = light;
        if (vk && (light & FFVS_GLL_TWOSIDE)) {
            /* the back face's material: its tracked components where there
             * is a colour to track, the specular one only with the term */
            u8 b = (u8)(g->back & FFVS_GLB_ALL);
            if (!(s->decl & FF_DECL_DIFFUSE))
                b &= (u8)~(FFVS_GLB_AMBIENT | FFVS_GLB_DIFFUSE | FFVS_GLB_SPECULAR | FFVS_GLB_EMISSIVE);
            if (!(b & FFVS_GLB_SPEC)) b &= (u8)~FFVS_GLB_SPECULAR;
            vk->gl_back = b;
            /* the viewer's vector is read by either face's specular term */
            if ((b & FFVS_GLB_SPEC) && s->local_viewer) vk->local_viewer = 1;
            if ((b & (FFVS_GLB_AMBIENT | FFVS_GLB_DIFFUSE | FFVS_GLB_SPECULAR | FFVS_GLB_EMISSIVE))) vk->has_diffuse = 1;
        }
        if (pk && (light & FFVS_GLL_SUMSPEC)) pk->specular_add = 0;
    }
    if (vk && g->pos_w) vk->gl_pos_w = 1;
    if (!vk) return;
    for (i = 0; i < FF_MAX_STAGES; i++) {
        if (!(vk->tc_out_mask & (1u << i)) || vk->tc_gen[i] != FFVS_TCG_PASSTHRU) continue;
        for (c = 0; c < 4; c++) {
            u32 m = g->texgen[i][c];
            if (!m || !glgen_ok(m, c)) continue;
            vk->tc_glgen[i][c] = (u8)m;
            if (m >= FFVS_GLGEN_SPHERE) need_normal = 1;
        }
    }
    if (need_normal && (s->decl & FF_DECL_NORMAL) && !vk->normal) {
        vk->normal = 1;
        vk->normalize = s->normalize_normals ? 1 : 0;
    }
}

static u8 validate_mcs(u32 src, u32 decl)
{
    if (src == FF_D3DMCS_COLOR1 && (decl & FF_DECL_DIFFUSE)) return FF_D3DMCS_COLOR1;
    if (src == FF_D3DMCS_COLOR2 && (decl & FF_DECL_SPECULAR)) return FF_D3DMCS_COLOR2;
    return FF_D3DMCS_MATERIAL;
}

static void build_vs(const struct ff_d3d_state *s, const struct ffps_key *pk, struct ffvs_key *k,
                     u8 light_order[FF_MAX_LIGHTS])
{
    u32 i, rhw = (s->decl & FF_DECL_XYZRHW) != 0, need_normal = 0, nl = 0;
    memset(k, 0, sizeof *k);
    k->version = FF_KEY_VERSION;
    k->xyzrhw = (u8)rhw;

    /* fog (Wine d3d9 visual.c test_fog: table fog uses depth; otherwise
     * XYZRHW and FOGVERTEXMODE NONE use the specular alpha) */
    if (!s->fog_enable) k->fog = FFVS_FOG_NONE;
    else if (s->fog_table_mode >= FF_D3DFOG_EXP && s->fog_table_mode <= FF_D3DFOG_LINEAR) k->fog = FFVS_FOG_DEPTH;
    else if (rhw || s->fog_vertex_mode == FF_D3DFOG_NONE || s->fog_vertex_mode > FF_D3DFOG_LINEAR) k->fog = FFVS_FOG_SPECALPHA;
    else {
        k->fog = s->fog_vertex_mode == FF_D3DFOG_LINEAR ? FFVS_FOG_LINEAR :
                 s->fog_vertex_mode == FF_D3DFOG_EXP ? FFVS_FOG_EXP : FFVS_FOG_EXP2;
        k->fog_range = s->range_fog ? 1 : 0;
    }

    k->point_size = s->draw_points ? 1 : 0;
    k->point_per_vertex = (u8)(k->point_size && (s->decl & FF_DECL_PSIZE));
    k->point_scale = (u8)(k->point_size && !rhw && s->point_scale_enable);

    /* texture coordinates */
    for (i = 0; i < FF_MAX_STAGES; i++) {
        const struct ff_tss *t = &s->tss[i];
        u32 gen = t->texcoordindex >> 16, src = t->texcoordindex & 0xffffu, count, out;
        if (gen > FFVS_TCG_SPHEREMAP || rhw) gen = FFVS_TCG_PASSTHRU;
        if (s->ps_is_ff && pk) out = i < pk->nstages && pk->st[i].tex;
        else out = gen != FFVS_TCG_PASSTHRU || (src < FF_MAX_STAGES && s->decl_tc_dims[src]);
        if (!out) continue;
        k->tc_out_mask |= (u8)(1u << i);
        k->tc_gen[i] = (u8)gen;
        if (gen == FFVS_TCG_PASSTHRU) {
            u32 d = src < FF_MAX_STAGES ? s->decl_tc_dims[src] : 0;
            if (d > 4) d = 4;
            k->tc_dims[i] = (u8)d;
            k->tc_src[i] = d ? (u8)src : 0;
        } else if (gen != FFVS_TCG_POSITION) {
            need_normal = 1;
        }
        if (rhw) {             /* pre-transformed: no texture matrix; PROJECTED still divides by the
                                * last coordinate (d3d8test ps_1_1 COUNT3 | PROJECTED, 2026-11-07) */
            k->tc_proj[i] = (u8)((t->ttff & FF_D3DTTFF_PROJECTED) && k->tc_dims[i] >= 2 && k->tc_dims[i] < 4);
            continue;
        }
        count = t->ttff & ~(u32)FF_D3DTTFF_PROJECTED;
        k->tc_xform[i] = (u8)(count >= 2 && count <= 4 ? count : 0);
        k->tc_proj[i] = (u8)((t->ttff & FF_D3DTTFF_PROJECTED) && k->tc_xform[i] != 4);
        if (gen == FFVS_TCG_PASSTHRU && !k->tc_dims[i]) k->tc_proj[i] = 0;   /* all zero anyway */
    }

    if (rhw) {
        k->has_diffuse = (s->decl & FF_DECL_DIFFUSE) ? 1 : 0;
        k->has_specular = (s->decl & FF_DECL_SPECULAR) ? 1 : 0;
        return;
    }

    /* vertex blending (D3DRS_VERTEXBLEND, D3DRS_INDEXEDVERTEXBLENDENABLE) */
    if (s->vertex_blend >= FF_D3DVBF_1WEIGHTS && s->vertex_blend <= FF_D3DVBF_3WEIGHTS)
        k->blend_weights = (u8)s->vertex_blend;
    if (s->vertex_blend == FF_D3DVBF_TWEENING && (s->decl & FF_DECL_POSITION1)) {
        k->tween = 1;
        k->tween_normal = (s->decl & FF_DECL_NORMAL1) ? 1 : 0;
    }
    if (s->indexed_blend && ((s->vertex_blend >= FF_D3DVBF_1WEIGHTS && s->vertex_blend <= FF_D3DVBF_3WEIGHTS) ||
                             s->vertex_blend == FF_D3DVBF_0WEIGHTS)) {
        if (s->decl & FF_DECL_BLENDIDX_UBYTE4) k->blend_indexed = FFVS_BLENDIDX_UBYTE4;
        else if (s->decl & FF_DECL_BLENDIDX_COLOR) k->blend_indexed = FFVS_BLENDIDX_COLOR;
    }

    /* lighting */
    k->lighting = s->lighting ? 1 : 0;
    if (k->lighting) {
        u32 n;
        /* order: directional, point, spot */
        for (n = 0; n < 3; n++) {
            u32 want = n == 0 ? FF_D3DLIGHT_DIRECTIONAL : n == 1 ? FF_D3DLIGHT_POINT : FF_D3DLIGHT_SPOT;
            for (i = 0; i < s->nlights && i < FF_MAX_LIGHTS; i++) {
                u32 t = s->light_type[i];
                /* DX6 parallel point lights are directional lights whose
                 * direction is the position (Wine glsl_shader.c); the HAL
                 * writes the to-light vector from the position (ffconst.h) */
                if (t == FF_D3DLIGHT_PARALLELPOINT) t = FF_D3DLIGHT_DIRECTIONAL;
                if (t != want || nl >= FF_MAX_LIGHTS) continue;
                if (light_order) light_order[nl] = (u8)i;
                nl++;
                if (n == 0) k->nlights_dir++;
                else if (n == 1) k->nlights_point++;
                else k->nlights_spot++;
            }
        }
        if (nl) need_normal = 1;
        k->specular = s->specular_enable ? 1 : 0;
        k->local_viewer = (u8)(k->specular && s->local_viewer);
        if (s->color_vertex) {
            k->diffuse_src = validate_mcs(s->diffuse_src, s->decl);
            k->ambient_src = validate_mcs(s->ambient_src, s->decl);
            k->emissive_src = validate_mcs(s->emissive_src, s->decl);
            k->specular_src = k->specular ? validate_mcs(s->specular_src, s->decl) : 0;
        }
    }
    if (light_order) for (i = nl; i < FF_MAX_LIGHTS; i++) light_order[i] = 0;
    if (need_normal && (s->decl & FF_DECL_NORMAL)) {
        k->normal = 1;
        k->normalize = s->normalize_normals ? 1 : 0;
    }

    /* vertex colours: record only when the program reads them */
    if (!k->lighting || k->diffuse_src == FF_D3DMCS_COLOR1 || k->ambient_src == FF_D3DMCS_COLOR1 ||
        k->emissive_src == FF_D3DMCS_COLOR1 || k->specular_src == FF_D3DMCS_COLOR1)
        k->has_diffuse = (s->decl & FF_DECL_DIFFUSE) ? 1 : 0;
    if (!k->lighting || !k->specular || k->fog == FFVS_FOG_SPECALPHA ||
        k->diffuse_src == FF_D3DMCS_COLOR2 || k->ambient_src == FF_D3DMCS_COLOR2 ||
        k->emissive_src == FF_D3DMCS_COLOR2 || k->specular_src == FF_D3DMCS_COLOR2)
        k->has_specular = (s->decl & FF_DECL_SPECULAR) ? 1 : 0;

    /* user clip planes: untransformed vertices only (the vertex program
     * has no view-space position for XYZRHW) */
    k->clip_planes = (s->decl & FF_DECL_XYZRHW) ? 0 : (u8)(s->clip_plane_enable & 0xffu);
}

u32 ff_state_unsupported(const struct ff_d3d_state *s)
{
    (void)s;                /* table fog behind a vertex shader and clip planes are generated now */
    return 0;
}

void ff_build_keys(const struct ff_d3d_state *s, struct ffvs_key *vk, struct ffps_key *pk,
                   u8 light_order[FF_MAX_LIGHTS])
{
    struct ffps_key tmp;
    build_ps(s, &tmp);
    if (pk) *pk = tmp;
    if (vk) build_vs(s, &tmp, vk, light_order);
}
