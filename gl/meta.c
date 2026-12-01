/* SPDX-License-Identifier: MIT */
/*
 * meta.c - drawing in window coordinates with the context's own pipeline
 * (docs/history/plans/gl11-plan.md WP3): what glBitmap, glDrawPixels and
 * glCopyPixels (drawpix.c) and a clear that the hardware's clear cannot
 * do (clear.c) draw their fragments with.
 *
 * GL makes the fragments of a bitmap or a pixel rectangle at window
 * positions, with the current raster position's depth, colour, texture
 * coordinates and eye distance (3.6.4, 3.7), and sends them through
 * texturing, fog and every per-fragment operation like any other. Here
 * they are quads: gl_meta_begin saves the state the transform and the
 * rasterisation of a quad depend on and sets
 *   - the modelview and the texture matrices to the identity, the
 *     projection to x' = 2 x / W - 1, y' = 2 y / H - 1, z' = 0, w' = 1,
 *     the viewport to the whole drawable and both ends of the depth range
 *     to z: a vertex (x, y) is the window position (x, y) at window depth
 *     z exactly (the viewport's z scale is 0 and its offset z), whatever
 *     the program's matrices, viewport and depth range are;
 *   - the vertices' own z to -dist, so the eye distance fog reads is dist
 *     (the fog distance mode set to GL's |z_eye| for the time);
 *   - lighting, coordinate generation, the clip planes, culling, the
 *     polygon modes, polygon offset, the polygon stipple and polygon
 *     smoothing off: none of them applies to these fragments;
 *   - with GL_META_TEX: unit 0 sampling `tex` with GL_REPLACE and the
 *     other units off (a pixel rectangle's image, D1);
 *   - GL 1.4's secondary colour and fog coordinate (3.6.4, 3.7, 3.9,
 *     3.10): every vertex has the secondary colour m->scol (0; glBitmap
 *     sets the raster secondary colour) and the fog coordinate dist (the
 *     raster distance, which fog reads under GL_FOG_COORDINATE as under
 *     the fragment depth); where lighting was on with the separate
 *     specular colour, GL_COLOR_SUM is on instead (3.9: the colour sum is
 *     applied under lighting whatever the enable says), so the quads'
 *     secondary colour is added as GL adds a lit one.
 * Everything else is the program's: the tests, blending, masks, fog, the
 * logic operation, and without GL_META_TEX its texture units, which
 * sample at the coordinates the vertices carry. Between gl_meta_begin and
 * its first draw the caller may change c->st further (masks, tests: a
 * clear); gl_meta_end puts back all of it. Nothing between the two may
 * call an entry that reads or keeps state.
 */
#include "gl_int.h"

void gl_meta_begin(struct gl_context *c, struct gl_meta *m, u32 flags, struct gl_texobj *tex, GLfloat z, GLfloat dist)
{
    struct gl_state *s = &c->st;
    struct gl_mat *p = &c->proj[c->proj_n - 1];
    u32 u;
    m->st = *s;
    m->mv = c->mv[c->mv_n - 1];
    m->proj = *p;
    for (u = 0; u < GL_TEX_UNITS; u++) m->tex[u] = c->tex[u][c->tex_n[u] - 1];
    m->bound0 = c->bound[0];
    m->env_mode0 = c->env_mode[0];
    m->lod_bias0 = c->lod_bias[0];
    m->flags = flags;
    m->dist = dist;
    m->scol[0] = m->scol[1] = m->scol[2] = m->scol[3] = 0;
    c->meta = 1;                        /* no transparency antialiasing on these quads (hwstate.c) */

    gl_mat_identity(&c->mv[c->mv_n - 1]);
    for (u = 0; u < GL_TEX_UNITS; u++) gl_mat_identity(&c->tex[u][c->tex_n[u] - 1]);
    memset(p, 0, sizeof *p);
    if (c->dr) {
        p->m[0] = 2.0f / (GLfloat)c->dr->d.width;
        p->m[5] = 2.0f / (GLfloat)c->dr->d.height;
        s->vp_w = (GLint)c->dr->d.width;
        s->vp_h = (GLint)c->dr->d.height;
    }
    p->m[12] = p->m[13] = -1.0f;
    p->m[15] = 1.0f;
    s->vp_x = s->vp_y = 0;
    s->depth_near = s->depth_far = z;
    s->fog_dist = GL_EYE_PLANE_ABSOLUTE_NV;
    if (((s->en >> GLC_LIGHTING) & 1) && s->light_color_control == GL_SEPARATE_SPECULAR_COLOR && gl_has_scolor())
        s->en |= 1ull << GLC_COLOR_SUM;     /* (under GL_SINGLE_COLOR the lit secondary colour is 0) */
    s->en &= ~((1ull << GLC_LIGHTING) | (63ull << GLC_CLIP_PLANE0) | (1ull << GLC_CULL_FACE) |
               (1ull << GLC_POLYGON_OFFSET_FILL) | (1ull << GLC_POLYGON_OFFSET_LINE) |
               (1ull << GLC_POLYGON_OFFSET_POINT) | (1ull << GLC_POLYGON_STIPPLE) | (1ull << GLC_POLYGON_SMOOTH));
    s->poly_front = s->poly_back = GL_FILL;
    for (u = 0; u < GL_TEX_UNITS; u++)
        s->unit_en[u] &= ~((1ull << GLC_TEXTURE_GEN_S) | (1ull << GLC_TEXTURE_GEN_T) | (1ull << GLC_TEXTURE_GEN_R) |
                           (1ull << GLC_TEXTURE_GEN_Q));
    if (flags & GL_META_TEX) {
        for (u = 0; u < GL_TEX_UNITS; u++) s->unit_en[u] &= ~GLC_UNIT_CAPS;
        s->unit_en[0] |= 1ull << GLC_TEXTURE_2D;
        c->bound[0] = tex;
        c->env_mode[0] = GL_REPLACE;
        c->lod_bias[0] = 0.0f;
    }
    c->dirty |= GL_D_ALL & ~GL_D_FB;
}

void gl_meta_end(struct gl_context *c, struct gl_meta *m)
{
    u32 u;
    c->st = m->st;
    c->mv[c->mv_n - 1] = m->mv;
    c->proj[c->proj_n - 1] = m->proj;
    for (u = 0; u < GL_TEX_UNITS; u++) c->tex[u][c->tex_n[u] - 1] = m->tex[u];
    c->bound[0] = m->bound0;
    c->env_mode[0] = m->env_mode0;
    c->lod_bias[0] = m->lod_bias0;
    c->meta = 0;
    c->dirty |= GL_D_ALL & ~GL_D_FB;
}

void gl_meta_vertex(const struct gl_meta *m, struct gl_vtxw *v, GLfloat x, GLfloat y, const GLubyte *col,
                    const GLfloat (*tc)[4])
{
    u32 u;
    v->pos[0] = x;
    v->pos[1] = y;
    v->pos[2] = -m->dist;
    v->pos[3] = 1.0f;
    memcpy(v->col, col, 4);
    v->nrm[0] = v->nrm[1] = 0.0f;
    v->nrm[2] = 1.0f;
    memcpy(v->scol, m->scol, 4);
    v->fog = m->dist;
    for (u = 0; u < GL_TEX_UNITS; u++) {
        if (tc) {
            memcpy(v->tc[u], tc[u], sizeof v->tc[u]);
        } else {
            v->tc[u][0] = v->tc[u][1] = v->tc[u][2] = 0.0f;
            v->tc[u][3] = 1.0f;
        }
    }
}

void gl_meta_quads(struct gl_context *c, const struct gl_vtxw *v, u32 n, u32 qmask)
{
    if (!n) return;
    gl_ffmap_src(c, qmask);
    gl_draw_vertices(c, GL_QUADS, v, n, gl_wide_layout(c));
}

void gl_meta_rect(struct gl_context *c, const struct gl_meta *m, GLfloat x0, GLfloat y0, GLfloat x1, GLfloat y1,
                  const GLubyte *col)
{
    struct gl_vtxw v[4];
    gl_meta_vertex(m, &v[0], x0, y0, col, NULL);
    gl_meta_vertex(m, &v[1], x1, y0, col, NULL);
    gl_meta_vertex(m, &v[2], x1, y1, col, NULL);
    gl_meta_vertex(m, &v[3], x0, y1, col, NULL);
    gl_meta_quads(c, v, 4, 0);
}
