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
 * Lighting and texture coordinate generation (G12, G21), fog (G10), clip
 * planes and the second unit (G8) add their rows here.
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
    ff_state_init(s);
    s->lighting = 0;                    /* GL_LIGHTING: G12 (logged at glEnable, state.c) */
    s->specular_enable = 0;
    s->fog_enable = 0;                  /* GL_FOG: G10 */
    s->clip_plane_enable = 0;           /* glClipPlane: G8 */
    s->dither_enable = gl_on(c, GLC_DITHER) ? 1u : 0u;
    s->rt_dither = c->dr && c->dr->d.color == GL_DRV_COLOR_B5G6R5 ? FFPS_DITHER_565 : FFPS_DITHER_NONE;
    if (c->unit_on[0]) {
        s->tex_target[0] = IR_TEX_2D;
        gl_tex_env_stage(c->env_mode[0], c->unit_base[0], &s->tss[0]);
        s->tss[0].texcoordindex = 0;
    } else {
        /* no texture: stage 0 off, the pixel is the primary colour */
        s->tss[0].colorop = FF_D3DTOP_DISABLE;
        s->tss[0].alphaop = FF_D3DTOP_DISABLE;
    }
    s->decl = FF_DECL_DIFFUSE;
    s->decl_tc_dims[0] = 2;
    s->decl_tc_dims[1] = 2;
    s->draw_points = 0;
    s->vs_is_ff = 1;
    s->ps_is_ff = 1;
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
    /* the normal matrix (FFVS_C_WV(0) + 4..6) and the light, fog, point and
     * texture constants come with the features that read them */
}

void gl_ffmap_ps_constants(const struct gl_context *c, GLfloat (*k)[4], u32 nvec)
{
    u32 u;
    memset(k, 0, nvec * sizeof k[0]);   /* fog: G10 */
    for (u = 0; u < GL_TEX_UNITS && (u32)FFPS_C_TSSCONST(u) < nvec; u++)
        memcpy(k[FFPS_C_TSSCONST(u)], c->env_color[u], sizeof k[0]);   /* GL_TEXTURE_ENV_COLOR */
}
