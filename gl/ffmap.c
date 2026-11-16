/*
 * ffmap.c - GL state into the fixed-function generators' state block
 * (struct ff_d3d_state, shader/frontend/keys.h) and their constants
 * (shader/frontend/ffconst.h); docs/plans/opengl-plan.md 4.2, 4.5.
 *
 * This is the one place where GL meets the generators' Direct3D-style
 * state. G1 maps untextured, unlit drawing:
 *   - the vertex: position and the primary colour of the immediate layout
 *     (gl_int.h struct gl_vtx; FF_DECL_DIFFUSE), no lighting, no fog, no
 *     clip planes, no point size output (GL's point size is the
 *     POINT_SIZE method, hwstate.c);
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
 * operations and selectors (keys.h ff_tss.gl). Lighting and texture
 * coordinate generation (G12, G21) add their rows here.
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

void gl_ffmap_state(const struct gl_context *c, struct ff_d3d_state *s)
{
    u32 u, last = 0, k;
    ff_state_init(s);
    s->lighting = 0;                    /* GL_LIGHTING: G12 (logged at glEnable, state.c) */
    s->specular_enable = 0;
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
    s->rt_dither = c->dr && c->dr->d.color == GL_DRV_COLOR_B5G6R5 ? FFPS_DITHER_565 : FFPS_DITHER_NONE;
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
    s->decl = FF_DECL_DIFFUSE;
    s->decl_tc_dims[0] = 2;
    s->decl_tc_dims[1] = 2;
    s->draw_points = 0;
    s->vs_is_ff = 1;
    s->ps_is_ff = 1;
}

/* GL_FOG_DISTANCE_MODE_NV -> keys.h FF_FOGDIST_* */
static u32 fog_distance(GLenum m)
{
    if (m == GL_EYE_RADIAL_NV) return FF_FOGDIST_EYE_RADIAL;
    if (m == GL_EYE_PLANE) return FF_FOGDIST_EYE_PLANE;
    return FF_FOGDIST_EYE_PLANE_ABS;
}

void gl_ffmap_keys(const struct gl_context *c, struct ffvs_key *vk, struct ffps_key *pk)
{
    struct ff_d3d_state s;
    gl_ffmap_state(c, &s);
    ff_build_keys(&s, vk, pk, NULL);
    ff_fog_distance(vk, pk, fog_distance(c->st.fog_dist));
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

void gl_ffmap_vs_constants(const struct gl_context *c, GLfloat (*k)[4], u32 nvec)
{
    memset(k, 0, nvec * sizeof k[0]);
    if (nvec > FFVS_C_PROJ + 3) rows(&k[FFVS_C_PROJ], &c->proj[c->proj_n - 1]);
    if (nvec > (u32)FFVS_C_WV(0) + 3) rows(&k[FFVS_C_WV(0)], &c->mv[c->mv_n - 1]);
    /* the clip planes in eye coordinates, as glClipPlane kept them (the
     * generators' view space is GL's eye space: world-view = modelview) */
    {
        u32 i;
        for (i = 0; i < GL_CLIP_PLANES && (u32)FFVS_C_CLIPPLANE + i < nvec; i++)
            memcpy(k[FFVS_C_CLIPPLANE + i], c->st.clip[i], sizeof k[0]);
    }
    /* the normal matrix (FFVS_C_WV(0) + 4..6) and the light, fog, point and
     * texture constants come with the features that read them */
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
