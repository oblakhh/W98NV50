/*
 * gl_int.h - gl/'s internal structures (docs/plans/opengl-plan.md 4.3-4.7).
 *
 * One process, one screen (gl_scr): the channel, the 3D context's fixed
 * buffers, the vertex ring, the program cache, the constant buffers'
 * shadows. Contexts hold GL state; a drawable holds a back buffer and a
 * depth/stencil buffer. The channel holds one context's state at a time
 * (gl_scr.owner): a switch marks everything dirty.
 *
 * Coordinates: GL's window origin is the lower left, the buffers are
 * stored top-down like the screen. The viewport transform flips y
 * (hwstate.c), so drawable row r is GL row height - 1 - r; scissors and
 * read-backs convert the same way.
 */
#ifndef NV50_GL_INT_H
#define NV50_GL_INT_H

#include "gl_drv.h"
#include "gen/gl_entries.h"
#include "g3d.h"
#include "shader.h"
#include "frontend/keys.h"
#include <stdarg.h>
#include <string.h>

/* ------------------------------------------------------------ limits */

#define GL_MV_DEPTH        32       /* GL_MAX_MODELVIEW_STACK_DEPTH, GL 1.1's minimum (caps.c) */
#define GL_PROJ_DEPTH       2       /* GL_MAX_PROJECTION_STACK_DEPTH */
#define GL_TEX_DEPTH        2       /* GL_MAX_TEXTURE_STACK_DEPTH (identity only until G12) */
#define GL_MAX_DIM       8192       /* drawable and viewport size (RT_HORIZ; caps.c) */

/* the vertex ring (4.3): 16 MiB in four segments, each guarded by the
 * fence of its last use (hal32/d3d/hw.c's scheme) */
#define GL_RING_SIZE   (16u << 20)
#define GL_RING_SEGS        4u
#define GL_STAGING_SIZE (2u << 20)  /* glReadPixels in bands of this */

/* ------------------------------------------------------------ vertices */

/* The immediate-mode layout (4.5): 36 bytes, the colour as unsigned bytes
 * in RGBA order (GL clamps colours to [0, 1] when it uses them, 2.13.9) */
struct gl_vtx {
    GLfloat pos[4];
    GLubyte col[4];
    GLfloat tc0[2];
    GLfloat tc1[2];
};
#define GL_VTX_BYTES 36u
#define GL_VTX_POS    0u
#define GL_VTX_COL   16u
#define GL_VTX_TC0   20u
#define GL_VTX_TC1   28u
/* most vertices one glBegin/glEnd may carry: one ring segment */
#define GL_VTX_MAX  (GL_RING_SIZE / GL_RING_SEGS / GL_VTX_BYTES)

/* ------------------------------------------------------------ state */

struct gl_mat { GLfloat m[16]; };   /* column-major, GL's layout: m[col * 4 + row] */

/* what has to go to the channel again (hwstate.c, draw.c) */
#define GL_D_FB        0x0001u      /* targets, zeta */
#define GL_D_VIEWPORT  0x0002u      /* viewport transform, depth range */
#define GL_D_SCISSOR   0x0004u
#define GL_D_RAST      0x0008u      /* shade model, faces, culling, polygon mode and offset, lines, points */
#define GL_D_ZSA       0x0010u      /* depth, stencil, alpha test */
#define GL_D_BLEND     0x0020u      /* blending, colour mask */
#define GL_D_PROG      0x0040u      /* state the program keys derive from (ffmap.c) */
#define GL_D_VSCONST   0x0080u      /* matrices */
#define GL_D_PSCONST   0x0100u
#define GL_D_VTXBIND   0x0200u      /* vertex arrays */
#define GL_D_ALL       0x03ffu

/* glEnable flags gl/ keeps (bit numbers) */
enum gl_cap {
    GLC_ALPHA_TEST = 0, GLC_BLEND, GLC_CULL_FACE, GLC_DEPTH_TEST, GLC_DITHER, GLC_SCISSOR_TEST,
    GLC_STENCIL_TEST, GLC_POLYGON_OFFSET_FILL, GLC_POLYGON_OFFSET_LINE, GLC_POLYGON_OFFSET_POINT,
    GLC_LINE_SMOOTH, GLC_POINT_SMOOTH,
    /* accepted and recorded, not drawn yet: the first glEnable logs */
    GLC_TEXTURE_2D, GLC_LIGHTING, GLC_FOG, GLC_LINE_STIPPLE, GLC_POLYGON_STIPPLE, GLC_POLYGON_SMOOTH,
    GLC_COLOR_LOGIC_OP, GLC_NORMALIZE, GLC_COLOR_MATERIAL, GLC_TEXTURE_1D, GLC_CLIP_PLANE0,
    GLC_CLIP_PLANE5 = GLC_CLIP_PLANE0 + 5, GLC_LIGHT0, GLC_LIGHT7 = GLC_LIGHT0 + 7,
    GLC_TEXTURE_GEN_S, GLC_TEXTURE_GEN_T, GLC_TEXTURE_GEN_R, GLC_TEXTURE_GEN_Q, GLC_AUTO_NORMAL,
    GLC_COUNT
};
#define GLC_FIRST_UNIMPL GLC_TEXTURE_2D

struct gl_state {
    u64 en;                         /* 1 << enum gl_cap */
    GLfloat clear_color[4];
    GLfloat clear_depth;
    GLint clear_stencil;
    GLint vp_x, vp_y, vp_w, vp_h;
    GLfloat depth_near, depth_far;
    GLint sc_x, sc_y, sc_w, sc_h;
    GLenum shade_model, front_face, cull_mode, poly_front, poly_back;
    GLfloat offset_factor, offset_units;
    GLenum alpha_func;
    GLfloat alpha_ref;
    GLenum blend_src, blend_dst;
    GLenum depth_func;
    GLboolean depth_mask;
    GLboolean color_mask[4];
    GLenum stencil_func;
    GLint stencil_ref;
    GLuint stencil_vmask, stencil_wmask;
    GLenum stencil_fail, stencil_zfail, stencil_zpass;
    GLfloat line_width, point_size;
    GLint pack_align, unpack_align;
    GLenum draw_buffer, read_buffer;
    GLenum hint[5];                 /* PERSPECTIVE, POINT_SMOOTH, LINE_SMOOTH, POLYGON_SMOOTH, FOG */
};

struct gl_context {
    struct gl_drawable *dr;
    u32 was_current;
    GLenum error;
    u32 dirty;
    struct gl_state st;
    /* matrices: the top of each stack is [n - 1] */
    GLenum matrix_mode;
    struct gl_mat mv[GL_MV_DEPTH], proj[GL_PROJ_DEPTH], tex[GL_TEX_DEPTH];
    u32 mv_n, proj_n, tex_n;
    /* immediate mode */
    u32 in_begin;
    GLenum prim;
    struct gl_vtx *vbuf;
    u32 nv, vcap;
    GLfloat color[4];               /* the current colour as given */
    GLubyte color_ub[4];            /* ... clamped and in bytes, what vertices take */
    GLfloat tc[4];                  /* the current texture coordinates (unit 0) */
    GLfloat normal[3];
    u32 logged;                     /* one-time log lines of this context (GL_LOG_*) */
};

#define GL_LOG_W        0x01u       /* glVertex4 with w != 1 */
#define GL_LOG_CLEARMASK 0x02u      /* glClear under a partial stencil mask */
#define GL_LOG_BIG      0x04u       /* a primitive beyond GL_VTX_MAX vertices */

struct gl_drawable {
    struct gl_drawable_desc d;
    struct gl_bo color, zeta;
    u32 format;                     /* NV_G80_SURFACE_FORMAT_* */
    u32 bpp;                        /* bytes a pixel */
    u32 last_seq;                   /* fence of the last kick that used the buffers */
};

/* a compiled fixed-function program in the code segments */
#define GL_MAX_PROGS 128
#define GL_MAX_DEFS   64
struct gl_prog {
    u8 used, stage;
    u32 hash, keylen;
    u8 key[128];
    u32 off;                        /* in its stage's code segment */
    struct sh_nv50_info info;       /* info.defs points at defs */
    struct sh_nv50_def defs[GL_MAX_DEFS];
};

struct gl_screen {
    struct gl_os os;
    int open, lost;
    struct pb *pb;
    struct gl_bo code, tls, stack, txc, cb, ring, staging;
    u32 last_seq;                   /* the last kick's fence */
    struct gl_context *owner;       /* the context whose state the channel has */
    struct gl_drawable *fb;         /* the drawable whose buffers are bound */
    u32 nctx, ndr;
    /* the vertex ring, in vertices */
    u32 ring_next;                  /* next free vertex */
    u32 ring_seq[GL_RING_SEGS];     /* fence of each segment's last use */
    u32 ring_used;                  /* segments written since the last kick */
    /* programs */
    struct gl_prog *progs;
    u32 seg_next[2];
    u32 ncompiled;
    const struct gl_prog *vp, *fp;  /* bound */
    /* the constant buffers (g3d.h G3D_CB_*) as the stream leaves them */
    u32 cb_shadow[4][G3D_CB_VS_USER_SIZE / 4];
    u8 cb_known[4];
    u32 cb_words[4];
    /* logs */
    u8 stub_logged[GL_E_COUNT];
    u64 cap_logged;                 /* glEnable of a cap not drawn yet: logged once (bit per cap) */
};

extern struct gl_screen gl_scr;
extern struct gl_context *gl_cur;

/* ------------------------------------------------------------ helpers */

void gl_log(const char *fmt, ...);
/* a tiny vsnprintf (%d %u %x %s %c %f, l ignored, width and '0' pad):
 * gl/ runs without a C runtime in the ICD */
u32  gl_vfmt(char *out, u32 size, const char *fmt, va_list ap);
u32  gl_fmt(char *out, u32 size, const char *fmt, ...);
void *gl_alloc(u32 bytes);
void gl_free(void *p);

void gl_error(struct gl_context *c, GLenum e);
void gl_stub_hit(enum gl_entry e);
#define GL_OUTSIDE(c) do { if ((c)->in_begin) { gl_error((c), GL_INVALID_OPERATION); return; } } while (0)

/* float maths without libm (the ICD has none) */
GLfloat gl_sqrtf(GLfloat x);
void gl_sincos(GLfloat rad, GLfloat *s, GLfloat *c);
static __inline GLfloat gl_clampf(GLfloat x) { return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x; }
static __inline u32 gl_fui(GLfloat f) { union { GLfloat f; u32 u; } x; x.f = f; return x.u; }
/* round(c * 255) of a colour clamped to [0, 1] */
static __inline GLubyte gl_ubyte(GLfloat f) { return (GLubyte)(gl_clampf(f) * 255.0f + 0.5f); }

/* GL 1.1 table 2.6: integer colour and normal components to floats */
#define GL_NUB(x) ((GLfloat)(x) / 255.0f)
#define GL_NB(x)  ((2.0f * (GLfloat)(x) + 1.0f) / 255.0f)
#define GL_NUS(x) ((GLfloat)(x) / 65535.0f)
#define GL_NS(x)  ((2.0f * (GLfloat)(x) + 1.0f) / 65535.0f)
#define GL_NUI(x) ((GLfloat)((GLdouble)(x) / 4294967295.0))
#define GL_NI(x)  ((GLfloat)((2.0 * (GLdouble)(x) + 1.0) / 4294967295.0))

/* ------------------------------------------------------------ the channel (context.c) */

/* kick everything emitted (the ring's segments get the fence) */
u32  gl_kick(void);
/* wait for fence seq; a timeout marks the screen lost (rule 7) */
int  gl_wait(u32 seq);
int  gl_idle(void);                 /* kick and wait */
/* n vertices of the ring for the CPU to write: the first vertex's index,
 * *cpu its address; ~0u if the ring cannot give them (lost) */
u32  gl_ring_alloc(u32 n, void **cpu);

/* ------------------------------------------------------------ matrix.c */

void gl_mat_identity(struct gl_mat *m);
void gl_mat_mul(struct gl_mat *r, const struct gl_mat *a, const struct gl_mat *b);   /* r = a * b */
struct gl_mat *gl_mat_top(struct gl_context *c);
void gl_matrix_init(struct gl_context *c);

/* ------------------------------------------------------------ state.c, get.c, caps.c */

void gl_state_init(struct gl_context *c);
int  gl_cap_index(GLenum cap);      /* enum gl_cap, or -1 */
static __inline int gl_on(const struct gl_context *c, int cap) { return (c->st.en >> cap) & 1; }

struct gl_limit { GLenum pname; u32 n; GLfloat v[2]; const char *test; };
const struct gl_limit *gl_caps_limit(GLenum pname);
const GLubyte *gl_caps_string(GLenum name);
gl_proc gl_caps_get_proc(const char *name);

/* ------------------------------------------------------------ fb.c */

int  gl_fb_alloc(struct gl_drawable *dr, u32 w, u32 h);
void gl_fb_free(struct gl_drawable *dr);
void gl_fb_bind(struct gl_drawable *dr);   /* targets and zeta on the channel */

/* ------------------------------------------------------------ draw.c */

/* everything a draw needs on the channel; 0: nothing to draw into */
int  gl_validate(struct gl_context *c);
/* the vertices of one primitive of type prim (GL_POINTS..GL_POLYGON) */
void gl_draw_vertices(struct gl_context *c, GLenum prim, const struct gl_vtx *v, u32 n);
void gl_prog_reset(void);

/* ------------------------------------------------------------ hwstate.c */

void gl_hw_emit(struct gl_context *c, u32 dirty);
/* the drawable rectangle [x0,x1) x [y0,y1) (top-down rows) of GL window
 * box (x, y, w, h), clipped to the drawable */
void gl_box_to_rows(const struct gl_drawable *dr, GLint x, GLint y, GLint w, GLint h,
                    u32 *x0, u32 *y0, u32 *x1, u32 *y1);

/* ------------------------------------------------------------ ffmap.c */

/* GL state -> the generators' D3D-style state block (shader/frontend/keys.h) */
void gl_ffmap_state(const struct gl_context *c, struct ff_d3d_state *s);
/* the fixed-function vertex program's constants (shader/frontend/ffconst.h),
 * k[0 .. nvec) */
void gl_ffmap_vs_constants(const struct gl_context *c, GLfloat (*k)[4], u32 nvec);
void gl_ffmap_ps_constants(const struct gl_context *c, GLfloat (*k)[4], u32 nvec);

#endif /* NV50_GL_INT_H */
