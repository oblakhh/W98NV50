/* SPDX-License-Identifier: MIT */
/*
 * rpos.c - the current raster position (GL 1.1 2.12; docs/history/plans/
 * gl11-plan.md WP3): glRasterPos4f, which the other 23 forms derive from
 * (tools/gen/gldispatch.py: z 0 and w 1 where a form has none), and
 * glGet's GL_CURRENT_RASTER_* values.
 *
 * glRasterPos treats its coordinates as a vertex's (2.12): the CPU
 * pipeline's vertex (swtnl.c gl_tnl_vertex) gives the eye and clip
 * coordinates, the colour (the lit one while lighting is on: the primary
 * colour, under GL 1.2's GL_SEPARATE_SPECULAR_COLOR without the specular
 * term; 1.2.1 keeps one raster colour, table 6.12, and glBitmap's
 * fragments have no secondary colour, as Mesa's), the texture
 * coordinates after generation and the texture matrices, and the eye
 * distance, its clip mask and its window coordinates. The position is
 * valid when the point lies in the view volume (-w <= x, y, z <= w) and
 * on the kept side of every enabled clip plane (2.11): no bit of the clip
 * mask; then the window coordinates are kept with the clip w. An invalid position leaves the
 * other values as they are (GL: undefined); glBitmap, glDrawPixels and
 * glCopyPixels then draw nothing (drawpix.c).
 *
 * Selection (5.2) counts a valid raster position as a hit: glRasterPos
 * tells select.c (gl_select_rpos). Feedback writes the position with the
 * pixel commands' tokens (gl_select_pixels).
 */
#include "gl_int.h"

void gli_RasterPos4f(struct gl_context *c, GLfloat x, GLfloat y, GLfloat z, GLfloat w)
{
    struct gl_rpos *r = &c->rpos;
    struct gl_tnl_in in;
    struct gl_tnl_out o;
    u32 u;
    GL_OUTSIDE(c);
    gl_tnl_in_current(c, &in);
    in.pos[0] = x;
    in.pos[1] = y;
    in.pos[2] = z;
    in.pos[3] = w;
    gl_tnl_vertex(c, &in, &o);
    r->valid = GL_FALSE;
    if (o.clipmask) return;             /* outside the view volume or a clip plane */
    memcpy(r->win, o.win, sizeof r->win);
    r->dist = o.dist;
    memcpy(r->color, o.color[0], sizeof r->color);
    r->index = c->index;
    for (u = 0; u < GL_TEX_UNITS; u++) memcpy(r->tc[u], o.tc[u], sizeof r->tc[u]);
    r->valid = GL_TRUE;
    gl_select_rpos(c);
}

/* glWindowPos3f (GL 1.4 2.12; the other 31 forms, core and ARB, derive
 * from it, glext.in; docs/plans/gl14-plan.md WP1): the stub's behaviour
 * until WP1 builds it */
void gli_WindowPos3f(struct gl_context *c, GLfloat x, GLfloat y, GLfloat z)
{
    gl_stub_hit(gl_entry_cur);
}

int gl_rpos_get(struct gl_context *c, GLenum pname, struct gl_val *r)
{
    const struct gl_rpos *p = &c->rpos;
    const GLfloat *t = p->tc[c->active_unit];                   /* GL_ARB_multitexture: the active unit's */
    switch (pname) {
    case GL_CURRENT_RASTER_POSITION: gl_set4(r, GL_K_INT, p->win[0], p->win[1], p->win[2], p->win[3]); return 1;
    case GL_CURRENT_RASTER_DISTANCE: gl_set1(r, GL_K_INT, p->dist); return 1;
    case GL_CURRENT_RASTER_COLOR: gl_set4(r, GL_K_COLOR, p->color[0], p->color[1], p->color[2], p->color[3]); return 1;
    case GL_CURRENT_RASTER_INDEX: gl_set1(r, GL_K_INT, p->index); return 1;
    case GL_CURRENT_RASTER_TEXTURE_COORDS: gl_set4(r, GL_K_INT, t[0], t[1], t[2], t[3]); return 1;
    case GL_CURRENT_RASTER_POSITION_VALID: gl_set1(r, GL_K_ENUM, p->valid); return 1;
    }
    return 0;
}
