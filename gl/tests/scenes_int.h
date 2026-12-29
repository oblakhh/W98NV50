/* SPDX-License-Identifier: MIT */
/*
 * scenes_int.h - what scenes.c gives the packages' scene files
 * (docs/history/plans/gl11-plan.md 3.4): the judging, the model, the texture,
 * depth and lighting models, and the tables gls_run walks.
 *
 * A package's file gl/tests/scenes_<pkg>.c defines its table
 * gls_scenes_<pkg>[] (ending with a NULL group) and gls_reset_<pkg>, which
 * runs before every scene of every table, after scenes.c's own reset, and
 * puts the state the package's scenes change back to GL's initial values
 * (errors it raises are cleared after it). gls_run runs scenes.c's table
 * first, then the packages' in the order below; a group may span tables
 * (WP1's lists scenes beside lists/undefined, WP3's read additions beside
 * the read group). Everything a scene file calls of scenes.c has the gls_
 * prefix; the files see each other's nothing.
 *
 * The model (scenes.c's head): GL window coordinates, pixel (i, j) has its
 * centre at (i + 0.5, j + 0.5), row 0 the lowest. gls_want holds the
 * picture the scene expects (RGBA bytes a pixel, e->w x e->h), gls_care how
 * a pixel is judged (0 not, 1 exactly, 2 interpolated, 3 a 4-bit texel),
 * gls_got what gls_read_all read back; gls_check compares. Under forced
 * FSAA (gls_ms_n() > 1) the m_ helpers cover each sample at gls_ms_off.
 */
#ifndef NV50_GL_SCENES_INT_H
#define NV50_GL_SCENES_INT_H

#include "scenes.h"
#include "nv50core/types.h"
#include <stdarg.h>
#include <stddef.h>

/* ------------------------------------------------------------ the tables */

extern const struct gls_scene gls_scenes_list[];        /* WP1: lists */
extern const struct gls_scene gls_scenes_attrib[];      /* WP2: attrib */
extern const struct gls_scene gls_scenes_pixel[];       /* WP3: pixstore, rpos, bitmap, drawpix, copypix, zsrect, read */
extern const struct gls_scene gls_scenes_teximage[];    /* WP4: tex1d, copytex, getteximage, texlevel, proxy, texborder,
                                                         * texindex */
extern const struct gls_scene gls_scenes_raster[];      /* WP5: stipple, logicop, edgeflag, wide, stencil/clear-mask */
extern const struct gls_scene gls_scenes_light[];       /* WP5b: light/two-side*, xform/vertex-w */
extern const struct gls_scene gls_scenes_eval[];        /* WP6: eval */
extern const struct gls_scene gls_scenes_select[];      /* WP7: select, feedback */
extern const struct gls_scene gls_scenes_get[];         /* WP9: basic/get-all, index, accum */
/* GL 1.2 and 1.3 (docs/history/plans/gl13-plan.md 3.7, 5): empty until their packages fill them */
extern const struct gls_scene gls_scenes_pix12[];       /* WP1: packed, pixstore/images */
extern const struct gls_scene gls_scenes_tex3d[];       /* WP3: tex3d */
extern const struct gls_scene gls_scenes_spec[];        /* WP4: spec */
extern const struct gls_scene gls_scenes_core12[];      /* WP5: core12 */
extern const struct gls_scene gls_scenes_core13[];      /* WP6, WP8: core13 */
extern const struct gls_scene gls_scenes_tex13[];       /* WP7: tex13 */
/* S3TC (docs/history/plans/s3tc-plan.md 3.7, 5): empty until its WP2 and WP3 fill it */
extern const struct gls_scene gls_scenes_s3tc[];        /* WP2, WP3: s3tc */
/* multisample pixel formats (docs/history/plans/msaa-plan.md 3.6, 5): empty until its WP2 fills it */
extern const struct gls_scene gls_scenes_msaa[];        /* WP2: msaa */
/* GL 1.4 (docs/history/plans/gl14-plan.md 3.7, 5): empty until their packages fill them */
extern const struct gls_scene gls_scenes_blend14[];     /* WP1: blend14 */
extern const struct gls_scene gls_scenes_swrap[];       /* WP1: swrap */
extern const struct gls_scene gls_scenes_wpos[];        /* WP1: wpos */
extern const struct gls_scene gls_scenes_mdraw[];       /* WP1: mdraw */
extern const struct gls_scene gls_scenes_tex14[];       /* WP2: tex14 */
extern const struct gls_scene gls_scenes_point14[];     /* WP4: point14 */
extern const struct gls_scene gls_scenes_scolor[];      /* WP5: scolor */
extern const struct gls_scene gls_scenes_fogcoord[];    /* WP5: fogcoord */
extern const struct gls_scene gls_scenes_genmip[];      /* WP6: genmip */
extern const struct gls_scene gls_scenes_depthtex[];    /* WP7: depthtex */
extern const struct gls_scene gls_scenes_shadow[];      /* WP7: shadow */
extern const struct gls_scene gls_scenes_core14[];      /* WP8: core14 */
extern const struct gls_scene gls_scenes_tex4[];        /* WP9: tex4 (four texture units) */
extern const struct gls_scene gls_scenes_taa[];         /* transparency antialiasing (docs/history/plans/transparency-aa-plan.md) */
void gls_reset_list(struct gls *e);
void gls_reset_attrib(struct gls *e);
void gls_reset_pixel(struct gls *e);
void gls_reset_teximage(struct gls *e);
void gls_reset_raster(struct gls *e);
void gls_reset_light(struct gls *e);
void gls_reset_eval(struct gls *e);
void gls_reset_select(struct gls *e);
void gls_reset_get(struct gls *e);
void gls_reset_pix12(struct gls *e);
void gls_reset_tex3d(struct gls *e);
void gls_reset_spec(struct gls *e);
void gls_reset_core12(struct gls *e);
void gls_reset_core13(struct gls *e);
void gls_reset_tex13(struct gls *e);
void gls_reset_s3tc(struct gls *e);
void gls_reset_msaa(struct gls *e);
void gls_reset_blend14(struct gls *e);
void gls_reset_swrap(struct gls *e);
void gls_reset_wpos(struct gls *e);
void gls_reset_mdraw(struct gls *e);
void gls_reset_tex14(struct gls *e);
void gls_reset_point14(struct gls *e);
void gls_reset_scolor(struct gls *e);
void gls_reset_fogcoord(struct gls *e);
void gls_reset_genmip(struct gls *e);
void gls_reset_depthtex(struct gls *e);
void gls_reset_shadow(struct gls *e);
void gls_reset_core14(struct gls *e);
void gls_reset_tex4(struct gls *e);
void gls_reset_taa(struct gls *e);
extern const struct gls_scene gls_scenes_pal[];         /* paltex, shpal (docs/history/plans/paletted.md S7, S8) */
void gls_reset_pal(struct gls *e);

/* may a scene use GL version v (12, 13, 14): v <= e->core (gls.core); if not,
 * one "info ... not offered" line and 0, and the scene returns without a
 * check. The extension rows' scenes ask their row's entries instead (NULL
 * from gls_bind_ext: the row is not given) */
int gls_core(struct gls *e, int v);
/* is `name` a word of the GL_EXTENSIONS the GL gives (a reported row; a
 * pending one is in force under GL_OPT_EXT_TEST without being named: a
 * scene of a row probes its feature, as scenes_s3tc.c's do, and fails only
 * where the name is given and the feature refused) */
int gls_has_ext(struct gls *e, const char *name);

/* ------------------------------------------------------------ judging */

/* one check: "ok   group/name what (config): message" or "FAIL ..." (%d %u %x %s %c) */
void gls_say(struct gls *e, int ok, const char *what, const char *fmt, ...);
/* "info group/name: message" */
void gls_note(struct gls *e, const char *fmt, ...);
/* "info name: message", outside a scene (scenes_texspeed.c) */
void gls_info(struct gls *e, const char *name, const char *fmt, ...);
/* read back the whole drawable (gls_got) and compare it with the model; 1: right */
int gls_check(struct gls *e, const char *what);
/* the GL error must be `wanted` (and every error is cleared) */
void gls_expect_error(struct gls *e, GLenum wanted, const char *what);
/* glReadPixels of the whole drawable as RGBA bytes into gls_got */
void gls_read_all(struct gls *e);
/* is pixel i of gls_got what gls_want says, within gls_care's tolerance */
int gls_pixel_ok(const struct gls *e, int i);

extern GLubyte *const gls_got;          /* GLS_MAX_W * GLS_MAX_H * 4 */
extern GLubyte *const gls_want;
extern unsigned char *const gls_care;   /* GLS_MAX_W * GLS_MAX_H; cleared before every scene */
extern double (*const gls_ms_off)[2];   /* sample s's position in its pixel (x right, y up) */
extern const unsigned char *const gls_pal;  /* the palette: 0, 32, 64, 96, 128, 255 (exact at 5 and 6 bits) */
int gls_ms_n(void);                     /* the samples a pixel the model covers (1 without forced FSAA) */
/* transparency antialiasing's model (scenes_taa.c): the samples a draw of
 * alpha a/255 under an alpha test passing from the 8-bit alpha pass8
 * covers at window pixel (x, y) (GL's) when `taa` (the decision took it;
 * else the plain test), by gls.taa_variant (the alpha sharpened, with
 * fw8 the quad's fwidth in 8-bit steps, or plain with TaaVariant 2);
 * *alt (may be NULL) the
 * other candidate where a sharpened alpha lies at half-way */
u32 gls_taa_cover(const struct gls *e, int a, int pass8, int x, int y, int fw8, int taa, u32 *alt);
/* the alpha such a draw writes: the sharpened alpha, or a/255 (TaaVariant 2, or not taken) */
double gls_taa_alpha(const struct gls *e, int a, int pass8, int fw8, int taa);
/* gls.taa_variant sharpens by the derivatives */
int gls_taa_deriv(const struct gls *e);

/* ------------------------------------------------------------ the model */

/* a vertex in window coordinates with its colour and clip w */
struct mv { double x, y, z, w; double c[4]; };

/* colour c of a draw stored in `bits` bits, read back as a byte */
int gls_qdraw(double c, int bits);
/* the byte glReadPixels gives for an n-bit stored component */
int gls_expand(int q, int bits);
/* the drawable's bits of channel ch (0 R .. 3 A) */
int gls_bits_of(const struct gls *e, int ch);
/* pixel (x, y) is colour c, judged `how` (gls_care); not judged */
void gls_m_set(struct gls *e, int x, int y, const double c[4], int how);
void gls_m_dc(struct gls *e, int x, int y);
/* forced FSAA: the samples inside (d[s] > 0: sample s's distance from the edges) take c */
void gls_m_cover(struct gls *e, int x, int y, const double *d, const double c[4], int how);
void gls_m_fill(struct gls *e, const double c[4]);
/* a window rectangle whose edges lie off the pixel centres; one whose edges may lie on them */
void gls_m_rect(struct gls *e, double x0, double y0, double x1, double y1, const double c[4]);
void gls_m_rect_exact(struct gls *e, double x0, double y0, double x1, double y1, const double c[4]);
/* a triangle (3.5.1), flat (flat != NULL) or interpolated perspective-correctly; its pixels not judged */
void gls_m_tri(struct gls *e, const struct mv *a, const struct mv *b, const struct mv *c, const double *flat);
void gls_m_tri_dc(struct gls *e, const struct mv *a, const struct mv *b, const struct mv *c);
/* a one-pixel segment by the diamond-exit rule (3.4.1) */
void gls_m_line(struct gls *e, double x0, double y0, double x1, double y1, const double *c);
/* window coordinates of object vertex v (4 components) under mvp (column-major) and viewport vp */
void gls_project(const double *mvp, const double *vp, const double *v, struct mv *o);
void gls_mat_mul(double *r, const double *a, const double *b);   /* r = a * b, column-major */
void gls_mat_id(double *m);
void gls_mat_ortho(double *m, double l, double r, double b, double t, double n, double f);
/* colour i of the palette (distinct, opaque), as doubles and bytes */
void gls_colour_of(int i, double c[4], GLubyte b[4]);
/* glClear of the colour buffer to (r, g, b, a) / 255, and the model */
void gls_clear_to(struct gls *e, int r, int g, int b, int a);
void gls_vtx(struct gls *e, double x, double y);                 /* glVertex2f */
void gls_col(struct gls *e, const GLubyte b[4]);                 /* glColor4ub */
struct mv gls_wv(double x, double y, const double *c);           /* a vertex at window (x, y), w 1; c NULL: white */
/* the triangles a primitive of n vertices is made of, each with its vertices in the order
 * that decides its facing, and their provoking vertices (table 2.2); the count */
unsigned gls_decompose(GLenum prim, unsigned n, unsigned tri[][3], unsigned *prov);
const char *gls_prim_name(GLenum p);                             /* "TRIANGLES", ... */

/* ------------------------------------------------------------ the texture model (GL 1.1 3.8) */

enum { MB_A = 1, MB_L, MB_LA, MB_I, MB_RGB, MB_RGBA };          /* base formats */
#define MT_MAX 64
#define MT_LV 7
struct mt {
    int w, h, nlvl, base;
    GLenum minf, magf, ws, wt;
    double border[4];
    unsigned char tx[MT_LV][MT_MAX * MT_MAX * 4];
};
void gls_mt_init(struct mt *t, int w, int h, int base);
void gls_mt_texel(const struct mt *t, int l, int i, int j, double o[4]);
void gls_mt_level(const struct gls *e, const struct mt *t, int l, double s, double tt, GLenum f, double o[4]);
void gls_mt_sample(const struct gls *e, const struct mt *t, double s, double tt, double lambda, double o[4]);
void gls_mt_pattern(struct mt *t, int w, int h, int seed);
/* table 3.11's environment `mode` on fragment colour f with texel t, environment colour c */
void gls_m_env(GLenum mode, int base, const double *f, const double *t, const double *c, double *o);
/* what the drawable holds after fragment c is blended SRC_ALPHA, ONE_MINUS_SRC_ALPHA over bytes bg */
void gls_m_over(const struct gls *e, const double *c, const int *bg, double *o);
void gls_tquad(struct gls *e, double x0, double y0, double x1, double y1, double s0, double t0, double s1, double t1);
void gls_m_tquad(struct gls *e, const struct mt *t, int x0, int y0, int x1, int y1, double s0, double t0, double s1,
                 double t1, double lambda, GLenum mode, const double *f, const double *cc, const int *blend_bg, int how);
/* glTexImage2D of the model's level l in client format fmt (unsigned bytes, unpack alignment 4) */
void gls_tex_upload(struct gls *e, const struct mt *t, int l, GLint internal, GLenum fmt);
void gls_tex_params(struct gls *e, const struct mt *t);

/* ------------------------------------------------------------ depth and stencil (read/depth's helpers) */

double gls_zstep(const struct gls *e);           /* one step of the depth buffer's resolution */
/* scissored depth (and stencil) clears of [x0, x1) x [y0, y1) */
void gls_zs_clear(struct gls *e, int x0, int y0, int x1, int y1, double z, int st, GLbitfield what);
/* a quad over [x0, x1) x [y0, y1), window depth z0 at x0 to z1 at x1 (under gls_zs_projection) */
void gls_zquad(struct gls *e, int x0, int y0, int x1, int y1, double z0, double z1);
void gls_zs_projection(struct gls *e);

/* ------------------------------------------------------------ the lighting model (GL 1.1 2.13.1) */

/* a light as the scene gives it, in eye coordinates; the spot's cosine is
 * given with its cutoff and the exponents are integers (no libm) */
struct mlight {
    int on;
    double amb[4], dif[4], spc[4], pos[4], dir[3];
    int exponent;
    double cutoff, cos_cutoff;
    double att[3];
};
struct mlit {
    struct mlight l[8];
    double mamb[4], mdif[4], mspc[4], memi[4];
    int shin;
    double lm_amb[4];
    int local, normalize, cm;
    GLenum cm_mode;
    double mv[16];                      /* the modelview the vertices are drawn under */
};
void gls_mlit_init(struct mlit *s);
/* the lit colour of eye position p with normal n and vertex colour col */
void gls_m_lit(const struct mlit *s, const double *p, const double *n, const double *col, double *out);
void gls_mlit_apply(struct gls *e, const struct mlit *s);        /* the model's state into GL */
void gls_lit_ortho(struct gls *e);
void gls_lit_window(const struct gls *e, const struct mlit *s, const double *p, struct mv *o);
void gls_lit_quad(struct gls *e, const struct mlit *s, double x0, double y0, double x1, double y1, double z,
                  const double *n);
void gls_lit_off(struct gls *e);

#endif /* NV50_GL_SCENES_INT_H */
