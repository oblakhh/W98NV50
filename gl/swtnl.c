/* SPDX-License-Identifier: MIT */
/*
 * swtnl.c - the CPU's vertex pipeline (docs/plans/gl11-plan.md WP7a):
 * one vertex through GL's transform (2.10), lighting (2.13, both faces),
 * coordinate generation (2.10.4) and the texture matrix, and the clipping
 * of points, lines and polygons, for glRasterPos, selection and feedback.
 *
 * The skeleton until WP7a builds it: the position through the modelview
 * and the projection, the colour (clamped) as both faces' and the texture
 * coordinates as given, the eye distance |z_eye| (GL 1.1 3.10's
 * approximation); no lighting, generation or texture matrix.
 */
#include "gl_int.h"

static void xform(const struct gl_mat *m, const GLfloat *v, GLfloat *o)
{
    u32 r;
    for (r = 0; r < 4; r++) o[r] = m->m[r] * v[0] + m->m[4 + r] * v[1] + m->m[8 + r] * v[2] + m->m[12 + r] * v[3];
}

void gl_tnl_vertex(struct gl_context *c, const struct gl_tnl_in *in, struct gl_tnl_out *out)
{
    u32 k, u;
    xform(&c->mv[c->mv_n - 1], in->pos, out->eye);
    xform(&c->proj[c->proj_n - 1], out->eye, out->clip);
    for (k = 0; k < 4; k++) out->color[0][k] = out->color[1][k] = gl_clampf(in->color[k]);
    for (u = 0; u < GL_TEX_UNITS; u++)
        for (k = 0; k < 4; k++) out->tc[u][k] = in->tc[u][k];
    out->dist = out->eye[2] < 0.0f ? -out->eye[2] : out->eye[2];
}
