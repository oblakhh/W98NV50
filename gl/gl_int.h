/* SPDX-License-Identifier: MIT */
/*
 * gl_int.h - gl/'s internal structures (docs/history/plans/opengl-plan.md
 * 4.3-4.7).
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
#include "pcache.h"
#include "shader.h"
#include "frontend/keys.h"
#include "g3d_tex.h"
#include <stdarg.h>
#include <string.h>

/* ------------------------------------------------------------ limits */

#define GL_MV_DEPTH        32       /* GL_MAX_MODELVIEW_STACK_DEPTH, GL 1.1's minimum (caps.c) */
#define GL_PROJ_DEPTH       2       /* GL_MAX_PROJECTION_STACK_DEPTH */
#define GL_TEX_DEPTH        2       /* GL_MAX_TEXTURE_STACK_DEPTH (applied since G21: ffmap.c) */
#define GL_MAX_DIM       8192       /* drawable and viewport size (RT_HORIZ; caps.c) */
/* texture units (GL_ARB_multitexture, GL 1.3 2.7; docs/history/plans/gl14-plan.md
 * WP9): every per-unit structure has four; how many GL takes and
 * GL_MAX_TEXTURE_UNITS reports is gl_units() (caps.c: its limit row, the
 * shell's gl_os.tex_units) */
#define GL_TEX_UNITS        4
/* the limits of the GL 1.1 completion (docs/history/plans/gl11-plan.md 5): the
 * sizes the packages build to; caps.c reports each only after its scene
 * passed (pending_limits[], rule 1) */
#define GL_LIST_NESTING    64       /* GL_MAX_LIST_NESTING (WP1, lists/nesting) */
#define GL_ATTRIB_DEPTH    16       /* GL_MAX_ATTRIB_STACK_DEPTH (WP2, attrib/depth) */
#define GL_CATTRIB_DEPTH   16       /* GL_MAX_CLIENT_ATTRIB_STACK_DEPTH (WP2, attrib/client) */
#define GL_PIXEL_MAP_MAX  256       /* GL_MAX_PIXEL_MAP_TABLE (WP3, drawpix/maps) */
#define GL_EVAL_ORDER      30       /* GL_MAX_EVAL_ORDER (WP6, eval/order-max) */
#define GL_NAME_DEPTH      64       /* GL_MAX_NAME_STACK_DEPTH (WP7, select/names) */
#define GL_LINE_WIDTH_MAX  10.0f    /* the top of GL_LINE_WIDTH_RANGE if M5 allows (WP5, wide/lines; Mesa nv50's) */
#define GL_POINT_SIZE_TOP  64.0f    /* the top of GL_POINT_SIZE_RANGE if M5 allows (WP5, wide/points; not
                                     * GL_POINT_SIZE_MAX, 1.4's point parameter) */
/* the limits of GL 1.2 and 1.3 (docs/history/plans/gl13-plan.md 3.6, 4): caps.c
 * reports each only after its scene passed and while its version is in
 * force (pending_limits[], gl_caps_core) */
#define GL_3D_MAX         512       /* GL_MAX_3D_TEXTURE_SIZE (WP3, tex3d/max-size): 1.2's minimum is 16 */
#define GL_ELEMENTS_VMAX  32768     /* GL_MAX_ELEMENTS_VERTICES (WP5, core12/range-max): a draw of this many is one
                                     * copy below arrays.c's 3 MiB */
#define GL_ELEMENTS_IMAX  65536     /* GL_MAX_ELEMENTS_INDICES (WP5, core12/range-max) */

/* the vertex ring (4.3): 16 MiB in four segments, each guarded by the
 * fence of its last use (hal32/d3d/hw.c's scheme) */
#define GL_RING_SIZE   (16u << 20)
#define GL_RING_SEGS        4u
#define GL_STAGING_SIZE (2u << 20)  /* glReadPixels in bands of this (the read-back buffer's size too) */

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

/* The wide immediate layouts (G21), for the primitives whose vertex
 * program reads more than the compact one has (ffmap.c gl_ffmap_needs: a
 * normal for lighting): the colour as above, the current normal, GL 1.4's
 * secondary colour as the colour is (unsigned bytes, clamped, its alpha
 * kept and unused: 3.9) and fog coordinate as given (2.7;
 * docs/history/plans/gl14-plan.md D6), then the four texture coordinates (s, t,
 * r, q) of each unit as given. A wide vertex is assembled whole (vbuf,
 * meta.c, drawpix.c: GL_VTXW_BYTES, every unit's coordinates); the ring
 * takes the layout's part of it (docs/history/plans/gl14-plan.md WP9): the wide
 * layout its first 72 bytes, units 0 and 1 (draws that sample on no unit
 * beyond them), the wide4 layout all 104, units 0 to 3 (a draw whose units
 * 2 or 3 may sample: gl_ffmap_needs GL_NEED_UNITS4) */
struct gl_vtxw {
    GLfloat pos[4];
    GLubyte col[4];
    GLfloat nrm[3];
    GLubyte scol[4];
    GLfloat fog;
    GLfloat tc[GL_TEX_UNITS][4];
};
#define GL_VTXW_BYTES 104u          /* struct gl_vtxw: a wide vertex as gl/ assembles it, and the wide4 layout */
#define GL_VTXW_POS    0u
#define GL_VTXW_COL   16u
#define GL_VTXW_NRM   20u
#define GL_VTXW_SCOL  32u
#define GL_VTXW_FOG   36u
#define GL_VTXW_TC(u) (40u + 16u * (u))
/* the immediate layouts (gl_context.imm_wide; the `layout` of
 * gl_draw_vertices) */
#define GL_LAYOUT_COMPACT 0u        /* struct gl_vtx, GL_VTX_BYTES */
#define GL_LAYOUT_WIDE    1u        /* struct gl_vtxw's first GL_VTXW_TC(2) = 72 bytes: units 0 and 1 */
#define GL_LAYOUT_WIDE4   2u        /* all of struct gl_vtxw: units 0 to 3 */
#define GL_VTXW_UNITS(l)  ((l) == GL_LAYOUT_WIDE4 ? GL_TEX_UNITS : 2u)  /* the units a wide layout carries */
#define GL_VTXW_STRIDE(l) GL_VTXW_TC(GL_VTXW_UNITS(l))                      /* its bytes a vertex in the ring */
/* most vertices of a wide primitive: one ring segment less the alignment */
#define GL_VTXW_MAX  ((GL_RING_SIZE / GL_RING_SEGS - 256u) / GL_VTXW_TC(2))
#define GL_VTXW4_MAX ((GL_RING_SIZE / GL_RING_SEGS - 256u) / GL_VTXW_BYTES)
typedef char gl_vtxw_size_check[sizeof(struct gl_vtxw) == GL_VTXW_BYTES && GL_VTXW_TC(2) == 72u &&
                                GL_VTXW_STRIDE(GL_LAYOUT_WIDE4) == GL_VTXW_BYTES ? 1 : -1];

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
#define GL_D_VTXBIND   0x0200u      /* the vertex program's inputs changed: arrays bound again */
#define GL_D_TEX       0x0400u      /* texture bindings and enables (tex.c gl_tex_validate) */
#define GL_D_STIPPLE   0x0800u      /* the polygon stipple's pattern (hwstate.c: its rows follow the drawable's height) */
#define GL_D_MS        0x1000u      /* multisample rasterization, alpha to coverage and to one, the sample mask, the
                                     * point rule (hwstate.c ms: GL 1.3 3.2.1, 4.1.3; docs/history/plans/msaa-plan.md WP2) */
#define GL_D_ALL       0x1fffu

/* glEnable flags gl/ keeps (bit numbers) */
enum gl_cap {
    GLC_ALPHA_TEST = 0, GLC_BLEND, GLC_CULL_FACE, GLC_DEPTH_TEST, GLC_DITHER, GLC_SCISSOR_TEST,
    GLC_STENCIL_TEST, GLC_POLYGON_OFFSET_FILL, GLC_POLYGON_OFFSET_LINE, GLC_POLYGON_OFFSET_POINT,
    GLC_LINE_SMOOTH, GLC_POINT_SMOOTH, GLC_TEXTURE_2D, GLC_CLIP_PLANE0, GLC_CLIP_PLANE5 = GLC_CLIP_PLANE0 + 5,
    GLC_FOG, GLC_LIGHTING, GLC_NORMALIZE, GLC_COLOR_MATERIAL, GLC_LIGHT0, GLC_LIGHT7 = GLC_LIGHT0 + 7,
    GLC_TEXTURE_GEN_S, GLC_TEXTURE_GEN_T, GLC_TEXTURE_GEN_R, GLC_TEXTURE_GEN_Q, GLC_TEXTURE_CUBE_MAP,
    GLC_RESCALE_NORMAL, GLC_TEXTURE_1D,
    GLC_INDEX_LOGIC_OP,             /* colour index (E1): kept and answered; an RGBA context has nothing it would
                                     * draw with (4.1.9), so its glEnable does not log */
    /* accepted and recorded; the first glEnable of one not in GLC_DRAWN_MASK logs (all are drawn now) */
    GLC_LINE_STIPPLE, GLC_POLYGON_STIPPLE, GLC_POLYGON_SMOOTH, GLC_COLOR_LOGIC_OP,
    GLC_AUTO_NORMAL,
    /* GL 1.2 and 1.3 (docs/history/plans/gl13-plan.md 3.5): gl_cap_index maps them
     * only while their version is in force (gl_caps_core), and their
     * package adds them to GLC_DRAWN_MASK. GLC_TEXTURE_3D is a unit's
     * (GL_TEXTURE_BIT, GL_ENABLE_BIT; WP3); the multisample ones are
     * GL_MULTISAMPLE_BIT's and GL_ENABLE_BIT's (1.3 4.1.3; WP6),
     * GLC_MULTISAMPLE initially on; drawn on a pixel format's sample
     * buffers (hwstate.c's GL_D_MS; docs/history/plans/msaa-plan.md WP2) */
    GLC_TEXTURE_3D, GLC_MULTISAMPLE, GLC_SAMPLE_ALPHA_TO_COVERAGE, GLC_SAMPLE_ALPHA_TO_ONE, GLC_SAMPLE_COVERAGE,
    /* GL 1.4 (docs/history/plans/gl14-plan.md 3.5): GL_COLOR_SUM (GL_FOG_BIT and
     * GL_ENABLE_BIT, 1.4 table 6.9), mapped by gl_has_scolor; drawn (WP5:
     * ffmap.c, the generators' specular add) */
    GLC_COLOR_SUM,
    /* GL_EXT_shared_texture_palette (pal.c; GL_TEXTURE_BIT and
     * GL_ENABLE_BIT), mapped by gl_has_shpal; drawn (gl_tex_validate) */
    GLC_SHARED_TEXTURE_PALETTE,
    GLC_COUNT,                     /* the enables of gl_state.en and unit_en (u64 words: at most 64) */
    /* the evaluator map enables (5.1; GL_ENABLE_BIT, GL_EVAL_BIT): bits of
     * gl_state.eval_en (GLC_EVAL_BIT), in the order of their GL values
     * (GL_MAP1_COLOR_4 .. GL_MAP1_VERTEX_4, GL_MAP2_COLOR_4 ..
     * GL_MAP2_VERTEX_4); accepted and recorded like the caps above */
    GLC_MAP1_COLOR_4 = GLC_COUNT, GLC_MAP1_VERTEX_4 = GLC_MAP1_COLOR_4 + 8,
    GLC_MAP2_COLOR_4, GLC_MAP2_VERTEX_4 = GLC_MAP2_COLOR_4 + 8,
    GLC_END
};
#define GLC_FIRST_UNIMPL GLC_LINE_STIPPLE
/* the caps from GLC_FIRST_UNIMPL on that are drawn by now (their packages
 * add them) and the evaluator maps (WP6): their glEnable logs nothing.
 * WP5: the stipples, the logic operation, polygon smoothing (hwstate.c);
 * GL 1.2's WP3: GL_TEXTURE_3D (tex.c); GL 1.3's WP6: the four multisample
 * enables, which have no effect without a multisample buffer (1.3 3.2.1,
 * 4.1.3) and have one on a pixel format's sample buffers
 * (docs/history/plans/msaa-plan.md WP2, hwstate.c): nothing to log;
 * GL 1.4's WP5: GL_COLOR_SUM (ffmap.c); GL_EXT_shared_texture_palette's
 * enable (gl_tex_validate) */
#define GLC_DRAWN_MASK ((1ull << GLC_AUTO_NORMAL) | (1ull << GLC_LINE_STIPPLE) | (1ull << GLC_POLYGON_STIPPLE) | \
                        (1ull << GLC_POLYGON_SMOOTH) | (1ull << GLC_COLOR_LOGIC_OP) | (1ull << GLC_TEXTURE_3D) | \
                        (1ull << GLC_MULTISAMPLE) | (1ull << GLC_SAMPLE_ALPHA_TO_COVERAGE) | \
                        (1ull << GLC_SAMPLE_ALPHA_TO_ONE) | (1ull << GLC_SAMPLE_COVERAGE) | (1ull << GLC_COLOR_SUM) | \
                        (1ull << GLC_SHARED_TEXTURE_PALETTE))
#define GLC_UNDRAWN(i) ((i) >= GLC_FIRST_UNIMPL && (i) < GLC_COUNT && !((GLC_DRAWN_MASK >> (i)) & 1))
#define GLC_EVAL_BIT(cap) (1u << ((cap) - GLC_MAP1_COLOR_4))
/* en, unit_en and gl_scr.cap_logged have a bit for each cap below GLC_COUNT,
 * eval_en one for each map enable */
typedef char gl_cap_count_check[GLC_COUNT <= 64 && GLC_END - GLC_COUNT <= 32 ? 1 : -1];
/* the enables each texture unit has its own of (GL_ARB_multitexture: the
 * active unit's; gl_state.unit_en) */
#define GLC_UNIT_CAPS ((1ull << GLC_TEXTURE_2D) | (1ull << GLC_TEXTURE_1D) | (1ull << GLC_TEXTURE_GEN_S) | \
                       (1ull << GLC_TEXTURE_GEN_T) | (1ull << GLC_TEXTURE_GEN_R) | (1ull << GLC_TEXTURE_GEN_Q) | \
                       (1ull << GLC_TEXTURE_CUBE_MAP) | (1ull << GLC_TEXTURE_3D))

#define GL_CLIP_PLANES    6         /* GL_MAX_CLIP_PLANES, GL 1.1's minimum (caps.c) */
#define GL_LIGHTS         8         /* GL_MAX_LIGHTS, GL 1.1's minimum (caps.c: light/eight) */

/* a light (2.13.2, table 6.10) as glLight keeps it: the position and the
 * spot direction in eye coordinates (through the modelview at the call) */
struct gl_light {
    GLfloat ambient[4], diffuse[4], specular[4];
    GLfloat pos[4];
    GLfloat dir[3];
    GLfloat exponent, cutoff;       /* GL_SPOT_EXPONENT, GL_SPOT_CUTOFF in degrees (180: no spot) */
    GLfloat att[3];                 /* GL_CONSTANT_, GL_LINEAR_, GL_QUADRATIC_ATTENUATION */
};
/* a material (table 6.9) */
struct gl_material {
    GLfloat ambient[4], diffuse[4], specular[4], emission[4];
    GLfloat shininess;
    GLfloat index[3];               /* GL_COLOR_INDEXES: kept, no pixel format is colour-index */
};

/* glPixelStore's state of one direction (3.6.1, 4.3.2; table 6.17,
 * GL_CLIENT_PIXEL_STORE_BIT): gl_context.pack, unpack */
struct gl_pixelstore {
    GLint row_length, skip_rows, skip_pixels;   /* 0 */
    GLint alignment;                /* 4 */
    GLboolean swap_bytes, lsb_first;            /* GL_FALSE */
    GLint skip_images, image_height;            /* GL 1.2 3.6.1, 4.3.2 (3D images): 0 (WP1) */
};

/* the pixel transfer state (3.6.3, table 6.17, GL_PIXEL_MODE_BIT) without
 * the maps (gl_context.pmap) */
struct gl_pixelxfer {
    GLboolean map_color, map_stencil;           /* GL_FALSE */
    GLint index_shift, index_offset;            /* 0 */
    GLfloat scale[4], bias[4];      /* GL_RED_SCALE .. GL_ALPHA_SCALE: 1; GL_RED_BIAS .. GL_ALPHA_BIAS: 0 */
    GLfloat depth_scale, depth_bias;            /* 1, 0 */
};

struct gl_state {
    u64 en;                         /* 1 << enum gl_cap, the per-unit ones (GLC_UNIT_CAPS) excepted */
    u64 unit_en[GL_TEX_UNITS];      /* the per-unit enables of each texture unit */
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
    GLenum draw_buffer, read_buffer;
    GLenum hint[5];                 /* PERSPECTIVE, POINT_SMOOTH, LINE_SMOOTH, POLYGON_SMOOTH, FOG */
    GLfloat clip[GL_CLIP_PLANES][4];/* glClipPlane's planes in eye coordinates (2.11) */
    /* fog (3.10, table 6.8): the colour clamped as GL keeps it; the
     * distance is GL_NV_fog_distance's mode (GL_EYE_PLANE_ABSOLUTE_NV
     * without the extension: GL 1.1's |z_eye|) */
    GLenum fog_mode, fog_dist;
    GLfloat fog_density, fog_start, fog_end, fog_index;
    GLfloat fog_color[4];
    /* lighting (2.13, tables 6.9-6.11; light.c) */
    struct gl_light light[GL_LIGHTS];
    struct gl_material mat[2];      /* front, back */
    GLfloat lm_ambient[4];          /* GL_LIGHT_MODEL_AMBIENT */
    GLboolean lm_local, lm_two;     /* GL_LIGHT_MODEL_LOCAL_VIEWER, GL_LIGHT_MODEL_TWO_SIDE */
    GLenum cm_face, cm_mode;        /* glColorMaterial */
    /* texture coordinate generation of each unit's s, t, r, q (2.10.4,
     * table 6.14; texgen.c): the mode, the object plane, the eye plane as
     * kept (p M^-1 at glTexGen) */
    GLenum gen_mode[GL_TEX_UNITS][4];
    GLfloat gen_obj[GL_TEX_UNITS][4][4], gen_eye[GL_TEX_UNITS][4][4];
    /* ---- the GL 1.1 completion's state (docs/history/plans/gl11-plan.md 3.2),
     * each with its attribute group (GL 1.1 tables 6.5-6.33) and its
     * initial value (state.c gl_state_init) */
    GLushort line_stipple;          /* GL_LINE_STIPPLE_PATTERN: 0xffff (GL_LINE_BIT; WP5) */
    GLint line_repeat;              /* GL_LINE_STIPPLE_REPEAT: 1 (GL_LINE_BIT; WP5) */
    u32 poly_stipple[32];           /* glPolygonStipple's rows, row 0 the lowest, bit 31 of a word the
                                     * leftmost pixel as GL unpacks it (MSB first): all ones
                                     * (GL_POLYGON_STIPPLE_BIT; WP5) */
    GLenum logic_op;                /* GL_LOGIC_OP_MODE: GL_COPY (GL_COLOR_BUFFER_BIT; WP5) */
    GLuint index_mask;              /* GL_INDEX_WRITEMASK: all ones (GL_COLOR_BUFFER_BIT; WP9, E1) */
    GLfloat clear_index;            /* GL_INDEX_CLEAR_VALUE: 0 (GL_COLOR_BUFFER_BIT; WP9, E1) */
    GLfloat clear_accum[4];         /* GL_ACCUM_CLEAR_VALUE: 0 (GL_ACCUM_BUFFER_BIT; WP9, E2) */
    struct gl_pixelxfer xfer;       /* GL_PIXEL_MODE_BIT (WP3) */
    GLfloat zoom_x, zoom_y;         /* GL_ZOOM_X, GL_ZOOM_Y: 1 (GL_PIXEL_MODE_BIT; WP3) */
    u32 eval_en;                    /* GLC_EVAL_BIT of the 18 map enables: 0 (GL_ENABLE_BIT, GL_EVAL_BIT; WP6) */
    GLint grid1_n;                  /* GL_MAP1_GRID_SEGMENTS: 1 (GL_EVAL_BIT; WP6) */
    GLfloat grid1_u[2];             /* GL_MAP1_GRID_DOMAIN: 0, 1 */
    GLint grid2_n[2];               /* GL_MAP2_GRID_SEGMENTS: 1, 1 (u, v) */
    GLfloat grid2_u[2], grid2_v[2]; /* GL_MAP2_GRID_DOMAIN: 0, 1, 0, 1 */
    /* ---- GL 1.2 and 1.3 (docs/history/plans/gl13-plan.md 3.5), each with its
     * attribute group (1.3 tables 6.5-6.33) and its initial value
     * (state.c gl_state_init); the enables are enum gl_cap's */
    GLenum light_color_control;     /* GL_LIGHT_MODEL_COLOR_CONTROL: GL_SINGLE_COLOR or GL_SEPARATE_SPECULAR_COLOR
                                     * (GL_LIGHTING_BIT; 1.2 2.13.1, gl_has_sepspec) */
    GLenum hint_tex_compression;    /* GL_TEXTURE_COMPRESSION_HINT: GL_DONT_CARE (GL_HINT_BIT; 1.3 5.6, WP6) */
    GLfloat sample_coverage;        /* GL_SAMPLE_COVERAGE_VALUE: 1 (GL_MULTISAMPLE_BIT; 1.3 4.1.3, WP6) */
    GLboolean sample_invert;        /* GL_SAMPLE_COVERAGE_INVERT: GL_FALSE (GL_MULTISAMPLE_BIT) */
    /* ---- GL 1.4 (docs/history/plans/gl14-plan.md 3.5), each with its attribute
     * group (1.4 tables 6.5-6.33) and its initial value (state.c
     * gl_state_init); GL_COLOR_SUM is enum gl_cap's */
    GLfloat blend_color[4];         /* GL_BLEND_COLOR: 0, 0, 0, 0, clamped (GL_COLOR_BUFFER_BIT; 4.1.7, WP1) */
    GLenum blend_eq;                /* GL_BLEND_EQUATION: GL_FUNC_ADD (GL_COLOR_BUFFER_BIT; WP1) */
    GLenum blend_src_a, blend_dst_a;/* GL_BLEND_SRC_ALPHA, _DST_ALPHA: GL_ONE, GL_ZERO; blend_src and blend_dst
                                     * are the RGB ones (GL_COLOR_BUFFER_BIT; WP1) */
    GLfloat point_min, point_max;   /* GL_POINT_SIZE_MIN: 0, GL_POINT_SIZE_MAX: 64 (GL_POINT_SIZE_TOP) (GL_POINT_BIT;
                                     * 3.3, WP4) */
    GLfloat point_fade;             /* GL_POINT_FADE_THRESHOLD_SIZE: 1 (GL_POINT_BIT; D2) */
    GLfloat point_atten[3];         /* GL_POINT_DISTANCE_ATTENUATION: 1, 0, 0 (GL_POINT_BIT) */
    GLenum fog_src;                 /* GL_FOG_COORDINATE_SOURCE: GL_FRAGMENT_DEPTH (GL_FOG_BIT; 3.10, WP5) */
    GLenum hint_genmip;             /* GL_GENERATE_MIPMAP_HINT: GL_DONT_CARE (GL_HINT_BIT; 5.6, WP6, D12) */
};

/* the current raster position (2.12, table 6.5, GL_CURRENT_BIT; WP3
 * rpos.c): window coordinates, the clip w, the eye distance and the
 * associated colour, index and texture coordinates */
struct gl_rpos {
    GLfloat win[4];                 /* GL_CURRENT_RASTER_POSITION: (0, 0, 0, 1) */
    GLfloat dist;                   /* GL_CURRENT_RASTER_DISTANCE: 0 */
    GLfloat color[4];               /* GL_CURRENT_RASTER_COLOR: (1, 1, 1, 1) */
    GLfloat index;                  /* GL_CURRENT_RASTER_INDEX: 1 */
    GLfloat tc[GL_TEX_UNITS][4];    /* GL_CURRENT_RASTER_TEXTURE_COORDS of each unit: (0, 0, 0, 1) */
    GLboolean valid;                /* GL_CURRENT_RASTER_POSITION_VALID: GL_TRUE */
    GLfloat scolor[4];              /* the raster secondary colour (GL 1.4 2.12; no 1.4 query): (0, 0, 0, 1)
                                     * (docs/history/plans/gl14-plan.md WP5) */
};

/* the pixel maps (3.6.3, table 6.17; WP3): map k is GL_PIXEL_MAP_I_TO_I +
 * k (I_TO_I, S_TO_S, I_TO_R, I_TO_G, I_TO_B, I_TO_A, R_TO_R, G_TO_G,
 * B_TO_B, A_TO_A), each of size[k] entries, initially one entry of 0; the
 * index maps' entries are integers kept as floats. Not part of any
 * attribute group. */
#define GL_PIXEL_MAPS 10
struct gl_pixelmaps {
    GLint size[GL_PIXEL_MAPS];
    GLfloat v[GL_PIXEL_MAPS][GL_PIXEL_MAP_MAX];
};

/* an evaluator map (5.1, table 6.18; WP6 eval.c): not part of any
 * attribute group. Initially order 1 (one control point: the target's
 * initial current value, which pts == NULL stands for) on [0, 1]. */
struct gl_map1 {
    GLint order;                    /* GL_ORDER */
    GLfloat u1, u2;                 /* GL_DOMAIN */
    GLfloat *pts;                   /* order points of the target's size (gl_alloc), NULL: the initial one */
};
struct gl_map2 {
    GLint uorder, vorder;
    GLfloat u1, u2, v1, v2;
    GLfloat *pts;                   /* uorder x vorder points, u fastest */
};
#define GL_MAPS 9                   /* the targets of each dimension: GL_MAP1_COLOR_4 + k, GL_MAP2_COLOR_4 + k */

/* selection and feedback (5.2, 5.3; WP7 select.c): not part of any
 * attribute group */
struct gl_select {
    GLuint *sel;                    /* glSelectBuffer's buffer and size (GL_SELECTION_BUFFER_POINTER, _SIZE) */
    GLsizei sel_size;
    u32 sel_n;                      /* words written since glRenderMode(GL_SELECT) */
    u32 hits;                       /* hit records written */
    u8 sel_overflow;
    u8 hit;                         /* a primitive hit since the last name-stack change */
    GLfloat zmin, zmax;             /* ... and the window depths it hit with */
    GLuint names[GL_NAME_DEPTH];    /* the name stack (GL_NAME_STACK_DEPTH = nnames) */
    u32 nnames;
    GLfloat *fb;                    /* glFeedbackBuffer's buffer, size and type (GL_FEEDBACK_BUFFER_*) */
    GLsizei fb_size;
    GLenum fb_type;
    u32 fb_n;
    u8 fb_overflow;
    u8 fb_reset;                    /* the next segment written starts the line stipple again
                                     * (GL_LINE_RESET_TOKEN) */
};

/* display lists (5.4; WP1 list.c); the generated entries of the list-able
 * commands test `compiling` */
struct gl_listns;                   /* list.c: a list namespace, shared like textures (DrvShareLists) */
struct gl_listbuild;                /* list.c: the list being compiled */
struct gl_lists {
    u8 compiling;                   /* between glNewList and glEndList */
    GLenum mode;                    /* GL_LIST_MODE: GL_COMPILE or GL_COMPILE_AND_EXECUTE; 0 outside */
    GLuint index;                   /* GL_LIST_INDEX: the list being compiled; 0 outside */
    GLuint base;                    /* GL_LIST_BASE: 0 (GL_LIST_BIT) */
    u32 depth;                      /* glCallList nesting while lists run (GL_LIST_NESTING) */
    struct gl_listns *ns;           /* NULL until list.c makes it */
    struct gl_listbuild *build;
};

/* the attribute stacks (6.1.14; WP2 attrib.c): GL_ATTRIB_DEPTH and
 * GL_CATTRIB_DEPTH entries, allocated at the first push */
struct gl_attrib_entry;             /* attrib.c */
struct gl_cattrib_entry;

/* ------------------------------------------------------------ vertex arrays (arrays.c) */

/* the client arrays (GL 1.1 2.8): one texture coordinate array a unit, the
 * last ones (a >= GL_ARR_TEX0 is a texture coordinate array). GL 1.4's
 * secondary colour and fog coordinate arrays (2.8; docs/history/plans/gl14-plan.md
 * WP5: GL_CLIENT_VERTEX_ARRAY_BIT, glInterleavedArrays turns them off) */
enum gl_arr { GL_ARR_VERTEX = 0, GL_ARR_NORMAL, GL_ARR_COLOR, GL_ARR_INDEX, GL_ARR_EDGE, GL_ARR_SCOLOR, GL_ARR_FOG,
              GL_ARR_TEX0, GL_ARR_COUNT = GL_ARR_TEX0 + GL_TEX_UNITS };
struct gl_array {
    const GLubyte *ptr;
    GLint size;
    GLenum type;
    GLsizei stride;                 /* as given: 0 is the elements packed */
    u32 step;                       /* bytes from one element to the next */
    u8 on;                          /* glEnableClientState */
};
/* a locked array's copy in the vertex ring (GL_EXT_compiled_vertex_array):
 * the elements of the locked range as the hardware fetches them */
struct gl_arr_copy {
    const GLubyte *ptr;             /* what it is a copy of */
    GLint size;
    GLenum type;
    u32 step;
    gpu_addr gpu;                   /* the locked range's first element */
    u32 stride, fmt, esize;         /* as fetched */
    u32 seg, gen;                   /* the ring segment and its generation (gl_screen.ring_gen) */
    u8 valid;
};

/* ------------------------------------------------------------ textures (tex.c) */

#define GL_TEX_LEVELS    13         /* levels of a 4096 x 4096 chain (G3D_TEX_MAX_LEVELS) */
#define GL_TEX_MAX     4096         /* GL_MAX_TEXTURE_SIZE (caps.c: tex/max-size) */
#define GL_CUBE_MAX    2048         /* GL_MAX_CUBE_MAP_TEXTURE_SIZE_ARB: six faces of 16 MiB at level 0, 128 MiB
                                     * with their levels (caps.c: cube/max-size) */
#define GL_TEX_HASH    1024         /* name buckets of a texture namespace */
#define GL_LOD_BIAS_MAX  15.0f      /* GL_MAX_TEXTURE_LOD_BIAS_EXT: the TSC's bias field ends at 15 255/256 (caps.c lodbias/max) */
#define GL_ANISO_MAX     16         /* GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT: the TSC's largest (7 << 20; caps.c aniso/max) */
#define GL_TIC_N       2048         /* TIC entries (g3d.h G3D_TXC_SIZE: 2048 of each) */
#define GL_TSC_N       2048

/* GL's base internal formats (GL 1.1 table 3.15; GL 1.4's DEPTH_COMPONENT,
 * 3.8.1, while gl_has_depth_tex) */
enum gl_base { GL_BASE_NONE = 0, GL_BASE_ALPHA, GL_BASE_LUMINANCE, GL_BASE_LUMINANCE_ALPHA, GL_BASE_INTENSITY,
               GL_BASE_RGB, GL_BASE_RGBA, GL_BASE_DEPTH,
               /* GL_EXT_paletted_texture's colour index formats (pal.c): an
                * image of indices, sampled as its table's base format */
               GL_BASE_INDEX, GL_BASE_COUNT };
/* what a texel is stored as (tex.c gl_tex_fmt): RGBA and RGB bytes (RGB with
 * alpha read as one), and one or two bytes for the luminance, alpha and
 * intensity formats, sampled through the TIC's swizzles; then the S3TC
 * block storages (docs/history/plans/s3tc-plan.md 3.4: RGB DXT1 with alpha read as
 * one, RGBA DXT1, DXT3, DXT5), 4x4 texels a block; then GL 1.4's depth
 * textures as 32-bit floats whatever resolution is asked
 * (docs/history/plans/gl14-plan.md D7: G3D_TF_Z32F, R32_FLOAT in kind 0x70, the
 * depth mode a TIC swizzle) */
enum gl_th { GL_TH_RGBA8 = 0, GL_TH_RGBX8, GL_TH_L8, GL_TH_A8, GL_TH_I8, GL_TH_LA8,
             GL_TH_DXT1_RGB, GL_TH_DXT1, GL_TH_DXT3, GL_TH_DXT5, GL_TH_Z32F, GL_TH_COUNT };
/* a storage's block: 4 (texels a side) for the DXT storages, 1 for the others */
static __inline u32 gl_th_block(u32 th)
{
    return th >= GL_TH_DXT1_RGB && th <= GL_TH_DXT5 ? 4u : 1u;
}
/* the bytes of a storage's block (of a texel when gl_th_block is 1) */
static __inline u32 gl_th_bytes(u32 th)
{
    switch (th) {
    case GL_TH_L8: case GL_TH_A8: case GL_TH_I8: return 1;
    case GL_TH_LA8: return 2;
    case GL_TH_DXT1_RGB: case GL_TH_DXT1: return 8;
    case GL_TH_DXT3: case GL_TH_DXT5: return 16;
    }
    return 4;
}

struct gl_tex_image {
    u32 w, h;                       /* 0: the level is not defined */
    u32 d;                          /* a 3D level's depth (GL 1.2 3.8.1; WP3), 0 for the other targets */
    GLint internal;                 /* the internal format as asked */
    u8 base, hw;                    /* enum gl_base, enum gl_th */
    u8 in_bo;                       /* its texels are the object's chain at this level */
    u8 border;                      /* GL_TEXTURE_BORDER as given (E4: the border texels are not stored; WP4) */
    u8 *idx;                        /* a colour index level's indices (GL_BASE_INDEX; pal.c): w x h (x d) bytes,
                                     * the chain holding them converted; NULL for any other */
};

/* A colour table of GL_EXT_paletted_texture (pal.c): a texture's, a
 * proxy's or the context's shared one (GL_EXT_shared_texture_palette).
 * Initially one RGBA entry (1, 1, 1, 1) (docs/history/plans/paletted.md G6) */
#define GL_PAL_MAX 256              /* the widest table kept (G2) */
struct gl_pal {
    GLint internal;                 /* GL_COLOR_TABLE_FORMAT_EXT as asked */
    u32 width;                      /* GL_COLOR_TABLE_WIDTH_EXT: a power of two up to GL_PAL_MAX; 0: a proxy that
                                     * could not be */
    u8 base;                        /* enum gl_base of internal */
    u32 stamp;                      /* unique to these contents (gl_screen.pal_stamp): a chain converted with it is
                                     * current */
    GLubyte rgba[GL_PAL_MAX * 4];   /* the entries as unpacked (R, G, B, A after the transfer); the base keeps its
                                     * components of them (pal.c) */
};

/* A texture object (3.8.8): a name, its parameters, its images, and the
 * chain in VRAM in Mesa's 2D miptree layout (g3d_tex) for the size and
 * storage of level 0, every level allocated; a cube map
 * (GL_ARB_texture_cube_map, G21) has six faces' images (img is +X's,
 * faces the other five's) and six chains one face stride apart; a 3D
 * texture (GL 1.2) one chain in Mesa's 3D layout (g3d_tex_level3d: each
 * level all its slices). */
struct gl_texobj {
    GLuint name;                    /* 0: a context's default texture */
    struct gl_texobj *next;         /* its namespace's hash chain */
    u32 refs;                       /* the name, every unit it is bound to */
    GLenum target;                  /* 0: a name glGenTextures gave, not bound yet; GL_TEXTURE_1D, GL_TEXTURE_2D,
                                     * GL_TEXTURE_CUBE_MAP_ARB, GL_TEXTURE_3D */
    GLenum min_filter, mag_filter, wrap_s, wrap_t;
    GLenum wrap_r;                  /* GL_TEXTURE_WRAP_R: a 3D texture's r (the sampler's wrap_p); kept and answered
                                     * on the other targets, which have no r to wrap */
    GLfloat border[4];
    GLfloat priority;
    GLfloat max_aniso;              /* GL_TEXTURE_MAX_ANISOTROPY_EXT: 1 .. GL_ANISO_MAX */
    /* GL_SGIS_texture_lod (GL 1.2 3.8.3): the levels sampled are
     * base_level .. min(max_level, the chain's last), the level of detail
     * (relative to base_level) is clamped to min_lod .. max_lod */
    GLint base_level, max_level;    /* 0, 1000 */
    GLfloat min_lod, max_lod;       /* -1000, 1000 */
    /* GL 1.4 (docs/history/plans/gl14-plan.md 3.5; table 6.15, GL_TEXTURE_BIT as
     * the bound objects' parameters, attrib.c): set by tex.c's packages */
    GLfloat lod_bias;               /* GL_TEXTURE_LOD_BIAS: 0 (3.8.8, version 14 only; WP2) */
    GLboolean gen_mipmap;           /* GL_GENERATE_MIPMAP: GL_FALSE (3.8.8; WP6) */
    GLenum depth_mode;              /* GL_DEPTH_TEXTURE_MODE: GL_LUMINANCE (3.8.5; WP7) */
    GLenum compare_mode;            /* GL_TEXTURE_COMPARE_MODE: GL_NONE (3.8.14; WP7) */
    GLenum compare_func;            /* GL_TEXTURE_COMPARE_FUNC: GL_LEQUAL (3.8.14, D8; WP7) */
    struct gl_tex_image img[GL_TEX_LEVELS];
    struct gl_tex_image *faces;     /* a cube map's faces 1..5 (-X, +Y, -Y, +Z, -Z), GL_TEX_LEVELS each */
    struct gl_bo bo;                /* the chain; handle 0: none */
    u32 w0, h0, nlvl;               /* the chain's level 0 and its levels */
    u32 d0;                         /* a 3D texture's level 0 depth (GL 1.2; WP3), 0 for the other targets */
    u32 face_stride;                /* a cube map's: bytes from one face's chain to the next */
    u8 chain_hw;                    /* enum gl_th of level 0: the TIC entry's format */
    u8 complete, complete_ver_ok;   /* GL's completeness (3.8.9) as of `version` */
    u8 logged;
    u32 version;                    /* bumped by every change a draw must see */
    u32 complete_ver;
    u32 pver;                       /* bumped by every parameter change (the TSC entry) */
    s32 tic;                        /* its TIC entry, -1: none (gl_tic_slot) */
    u32 tsc, tsc_gen, tsc_pver;     /* its TSC entry while tsc_gen, tsc_pver and tsc_force hold */
    u32 tsc_force;                  /* gl_scr.aniso_force when the entry was made */
    u32 tsc_bias;                   /* the bias it was made with: object's + unit's, clamped (the float's bits) */
    u32 batch;                      /* the last batch (gl_scr.batch) a draw or an upload used it in */
    struct gl_genmip_keep *gm;      /* what its faces' last mipmap chains on the CPU left (genmip.c), NULL: none */
    /* GL_EXT_paletted_texture (pal.c): its table, and what its colour
     * index levels' texels in the chain were converted with */
    struct gl_pal *pal;             /* NULL: the initial one (gl_pal_init) */
    u32 pal_conv;                   /* the stamp of the table its colour index levels were converted with, 0: none */
    u8 pal_base;                    /* that table's base format (the border colour's, tsc_of) */
};

/* the texture names of one context or of contexts sharing them
 * (DrvShareLists); the default textures are each context's own */
struct gl_texns {
    u32 refs;                       /* contexts */
    u32 nobj;                       /* named objects, glGenTextures' unbound names included */
    GLuint next_gen;                /* where glGenTextures looks next */
    struct gl_texobj *hash[GL_TEX_HASH];
};

/* a TIC entry: the texture it describes and the work that may read it */
struct gl_tic_slot {
    struct gl_texobj *obj;          /* NULL: describes nothing now */
    u32 seq;                        /* the fence of the last kicked batch that bound it (0: none) */
    u32 batch;                      /* the last batch that bound it */
};

/* a buffer freed once the fence of the work that used it has passed */
struct gl_dfree {
    struct gl_bo bo;
    u32 seq;                        /* 0: the batch not yet kicked used it (the next kick's fence) */
};

/* GL_EXT/ARB_texture_env_combine's state of a unit (and
 * GL_NV_texture_env_combine4's fourth source and operand), used while its
 * GL_TEXTURE_ENV_MODE is GL_COMBINE or GL_COMBINE4_NV */
struct gl_combine {
    GLenum rgb, alpha;              /* GL_COMBINE_RGB, GL_COMBINE_ALPHA */
    GLenum src_rgb[4], src_alpha[4];
    GLenum op_rgb[4], op_alpha[4];
    u8 rgb_shift, alpha_shift;      /* GL_RGB_SCALE, GL_ALPHA_SCALE: 1, 2, 4 as 0, 1, 2 */
};

struct gl_context {
    struct gl_drawable *dr;
    u32 was_current;
    GLenum error;
    u32 dirty;
    struct gl_state st;
    /* matrices: the top of each stack is [n - 1] */
    GLenum matrix_mode;
    struct gl_mat mv[GL_MV_DEPTH], proj[GL_PROJ_DEPTH], tex[GL_TEX_UNITS][GL_TEX_DEPTH];
    u32 mv_n, proj_n, tex_n[GL_TEX_UNITS];
    /* immediate mode: vbuf holds nv vertices of the compact layout (struct
     * gl_vtx) or, while imm_wide, whole wide vertices (struct gl_vtxw) of
     * the wide or the wide4 layout; room for vcap wide vertices */
    u32 in_begin;
    GLenum prim;
    void *vbuf;
    u32 nv, vcap;
    u8 imm_wide;                    /* GL_LAYOUT_* of the primitive being assembled */
    u8 imm_q;                       /* the units a vertex of this primitive had a q other than 1 for */
    u8 tc_qmask;                    /* the units whose current q is not 1 */
    u8 src_q;                       /* the draw being validated: the units whose coordinates may have a q
                                     * other than 1 (ffmap.c: projected per fragment) */
    u8 src_points;                  /* the draw being validated makes points while the attenuation is on
                                     * (ffmap.c gl_ffmap_prim: the program's point size) */
    GLfloat color[4];               /* the current colour as given */
    GLubyte color_ub[4];            /* ... clamped and in bytes, what vertices take */
    GLfloat tc[GL_TEX_UNITS][4];    /* the current texture coordinates of each unit */
    GLfloat tcv[GL_TEX_UNITS][2];   /* ... s and t, what the compact layout takes (q is 1 there) */
    GLfloat normal[3];
    u32 logged;                     /* one-time log lines of this context (GL_LOG_*) */
    u8 meta;                        /* between gl_meta_begin and gl_meta_end: a pass of the driver's own,
                                     * which transparency antialiasing leaves alone */
    u32 taa_seen[16], taa_nseen;    /* transparency antialiasing's decisions logged (hwstate.c) */
    u32 taa_sharp;                  /* the programs' sharpened alpha (gl_hw_taa_sharp), as they were built */
    /* GL_ARB_multitexture: the unit glBindTexture, glTexEnv, glEnable(GL_TEXTURE_2D)
     * and the texture matrix act on, and the one glTexCoordPointer sets */
    u32 active_unit, client_unit;
    /* vertex arrays (arrays.c) */
    struct gl_array arr[GL_ARR_COUNT];
    u8 locked;                      /* glLockArraysEXT */
    u32 lock_first, lock_count;
    u32 lock_mask;                  /* 1 << enum gl_arr: the arrays enabled at the lock */
    struct gl_arr_copy lk[GL_ARR_COUNT];
    /* textures (tex.c) */
    struct gl_texns *ns;
    struct gl_texobj *def;          /* the default texture, name 0 */
    struct gl_texobj *bound[GL_TEX_UNITS];   /* GL_TEXTURE_BINDING_2D of each unit, never NULL */
    struct gl_texobj *def_cube;     /* the default cube map, name 0 (GL_ARB_texture_cube_map) */
    struct gl_texobj *bound_cube[GL_TEX_UNITS];  /* GL_TEXTURE_BINDING_CUBE_MAP_ARB, never NULL */
    GLenum env_mode[GL_TEX_UNITS];
    GLfloat env_color[GL_TEX_UNITS][4];
    struct gl_combine comb[GL_TEX_UNITS];
    GLfloat lod_bias[GL_TEX_UNITS]; /* GL_EXT_texture_lod_bias: GL_TEXTURE_LOD_BIAS_EXT of each unit */
    /* what gl_tex_validate found for the program keys (ffmap.c) */
    u8 unit_on[GL_TEX_UNITS];       /* TEXTURE_2D (or the cube map) on and its texture complete */
    u8 unit_base[GL_TEX_UNITS];     /* enum gl_base of the texture it samples (its base level's) */
    /* what the context drew, for the log lines at its end (context.c) */
    struct {
        u32 arr, expanded, imm;         /* array draws, those drawn vertex by vertex (arrays.c expand), glBegin/glEnd draws */
        u32 arr_kv, arr_ki;             /* array draws: vertices in their ranges, indices; in 1024s */
        u32 arr_v, arr_i;               /* ... the remainders below 1024 */
        u32 imm_kv, imm_v;              /* immediate vertices */
        /* bytes the CPU wrote into the vertex ring, in KiB and the bytes
         * below one (GL_STAT_ADD): raw copies at the client's stride
         * (arrays.c raw_copy), conversions (convert, for unlocked arrays),
         * the copies of locked arrays (made once a lock, raw or converted),
         * immediate vertices (glBegin/glEnd and expanded draws) */
        u32 raw_kb, conv_kb, lock_kb, imm_kb;
        u32 raw_b, conv_b, lock_b, imm_b;
        u32 lock_reuse;                 /* inputs drawn from a lock's copy an earlier draw made */
        u32 progs, vsconst, psconst;    /* validations that bound other programs, uploaded constants */
        /* texels encoded into S3TC blocks (texcomp.c gl_tc_put_rgba), in
         * 1024s and the remainder, and the time the encoding and upload
         * took (gl_os time_us) */
        u32 tc_kt, tc_t;
        u64 tc_us;
        /* GL 1.4's mipmap chains generated (genmip.c): by the 2D engine,
         * on the CPU (the time it took, gl_os time_us) and of those with a
         * read-back of the base level, and of those the ones made only
         * over a sub-image's footprint */
        u32 gm_gpu, gm_cpu, gm_rb, gm_fp;
        u64 gm_cpu_us;
        /* GL_EXT_paletted_texture (pal.c): chains of colour index levels
         * converted at a draw (a table changed or not yet applied), and
         * their texels in 1024s and the remainder */
        u32 pal_conv, pal_kt, pal_t;
    } stat;
    u8 unit_cube[GL_TEX_UNITS];     /* it samples its cube map (GL_TEXTURE_CUBE_MAP_ARB wins over 2D) */
    u8 unit_3d[GL_TEX_UNITS];       /* it samples its 3D texture (GL 1.2: before 2D, after the cube map) */
    u8 unit_shadow[GL_TEX_UNITS];   /* it compares (GL 1.4 3.8.14: a depth texture under GL_COMPARE_R_TO_TEXTURE):
                                     * the key's ff_tss.shadow and the TSC's compare, in step */
    struct gl_texobj *unit_obj[GL_TEX_UNITS];    /* the texture it samples (gl_tex_touch), NULL: none */
    /* ---- the GL 1.1 completion's state (docs/history/plans/gl11-plan.md 3.2),
     * each with its attribute group and initial value (context.c) */
    /* current values (table 6.5, GL_CURRENT_BIT) */
    GLfloat index;                  /* GL_CURRENT_INDEX: 1 (WP9, E1) */
    GLboolean edge;                 /* GL_EDGE_FLAG: GL_TRUE (WP5) */
    /* GL 1.4's current values (2.7, table 6.5, GL_CURRENT_BIT;
     * docs/history/plans/gl14-plan.md 3.5, WP5; the raster secondary colour is
     * rpos.scolor) */
    GLfloat scolor[4];              /* GL_CURRENT_SECONDARY_COLOR: (0, 0, 0, 1) */
    GLubyte scolor_ub[4];           /* ... clamped and in bytes, what vertices take (the wide layout, the
                                     * constant of an array that is off) */
    GLfloat fogcoord;               /* GL_CURRENT_FOG_COORDINATE: 0 */
    /* the edge flags of the primitive being assembled (imm.c, WP5): kept
     * a byte a vertex in ebuf (room for ecap) from its first vertex whose
     * flag is FALSE on (imm_edge), else every flag is TRUE */
    u8 *ebuf;
    u32 ecap;
    u8 imm_edge;
    struct gl_rpos rpos;            /* the current raster position (WP3) */
    /* client state (GL_CLIENT_PIXEL_STORE_BIT; WP3 pixel.c) */
    struct gl_pixelstore pack, unpack;
    /* the pixel maps (no attribute group; WP3) */
    struct gl_pixelmaps pmap;
    struct gl_texobj *px_tex;       /* glDrawPixels' and glCopyPixels' scratch texture, NULL: none yet (WP3) */
    /* 1D textures (WP4): stored as 2D chains of height 1; set up by tex.c,
     * NULL until it does */
    struct gl_texobj *def_1d;       /* the default 1D texture, name 0 */
    struct gl_texobj *bound_1d[GL_TEX_UNITS];   /* GL_TEXTURE_BINDING_1D of each unit (GL_TEXTURE_BIT) */
    /* 3D textures (GL 1.2 3.8.1; docs/history/plans/gl13-plan.md WP3): set up by
     * tex.c, NULL until it does */
    struct gl_texobj *def_3d;       /* the default 3D texture, name 0 */
    struct gl_texobj *bound_3d[GL_TEX_UNITS];   /* GL_TEXTURE_BINDING_3D of each unit (GL_TEXTURE_BIT) */
    struct gl_tex_image proxy[4][GL_TEX_LEVELS];/* GL_PROXY_TEXTURE_1D, _2D (WP4), _3D's (GL 1.2; WP3) and
                                                 * _CUBE_MAP's (GL_ARB_texture_cube_map, GL 1.3; WP6) levels */
    /* GL_EXT_paletted_texture (pal.c; no attribute group): the four proxies'
     * tables (no entries are read) and GL_EXT_shared_texture_palette's
     * shared table (NULL: the initial one, gl_pal_init); its enable is
     * GLC_SHARED_TEXTURE_PALETTE */
    struct gl_pal *proxy_pal[4];
    struct gl_pal *shpal;
    /* evaluators (no attribute group but the enables and grids in st; WP6) */
    struct gl_map1 map1[GL_MAPS];   /* GL_MAP1_COLOR_4 + k */
    struct gl_map2 map2[GL_MAPS];   /* GL_MAP2_COLOR_4 + k */
    /* display lists (GL_LIST_BIT: list.base; WP1) */
    struct gl_lists list;
    /* the attribute stacks (WP2) */
    struct gl_attrib_entry *attrib;             /* GL_ATTRIB_DEPTH entries, NULL until the first push */
    u32 attrib_n;                               /* GL_ATTRIB_STACK_DEPTH */
    struct gl_cattrib_entry *cattrib;           /* GL_CATTRIB_DEPTH entries */
    u32 cattrib_n;                              /* GL_CLIENT_ATTRIB_STACK_DEPTH */
    /* the render mode (5.2, 5.3; WP7): every draw hands over to select.c
     * while it is not GL_RENDER (draw.c gl_draw_vertices, arrays.c draw) */
    GLenum render_mode;             /* GL_RENDER_MODE: GL_RENDER */
    struct gl_select sel;
};

#define GL_LOG_BIG      0x04u       /* a primitive beyond GL_VTX_MAX vertices */
#define GL_LOG_Q        0x08u       /* glTexCoord4 with q != 1 */
#define GL_LOG_TEX1D    0x10u       /* 1D textures */
#define GL_LOG_TEXBORDER 0x20u      /* a texture image with a border */
#define GL_LOG_TEXFMT   0x40u       /* the first S3TC image of 64 K texels or more encoded (texcomp.c gl_tc_put_rgba) */
#define GL_LOG_ARRBIG   0x80u       /* an array draw larger than the ring gives one draw: expanded */
#define GL_LOG_READBITMAP 0x4000u   /* glReadPixels of stencil indices as GL_BITMAP */
#define GL_LOG_UNITNUM  0x8000u     /* glMultiTexCoordARB with a unit's number as its target */
#define GL_LOG_PIXSTORE 0x100u      /* glPixelStore of a value not implemented (pixel.c) */
#define GL_LOG_GET      0x200u      /* glGet of a value not answered (get.c) */
#define GL_LOG_READ     0x400u      /* glReadPixels of a type not implemented (fb.c) */
#define GL_LOG_MATBEGIN 0x20000u    /* glMaterial between glBegin and glEnd (light.c, E3) */
/* the GL 1.1 completion's (docs/history/plans/gl11-plan.md 2) */
#define GL_LOG_DRAWPIX_TEX 0x40000u /* D1: a pixel rectangle while a texture unit is on (WP3) */
#define GL_LOG_POLYSMOOTH  0x80000u /* E5: GL_POLYGON_SMOOTH drawn aliased (WP5) */
#define GL_LOG_ACCUM    0x100000u   /* E2: glAccum without an accumulation buffer (WP9) */
#define GL_LOG_LOGICOP16 0x200000u  /* M3's fallback: logic operations off at 16 bpp (WP5) */
#define GL_LOG_NESTING  0x400000u   /* a glCallList beyond GL_MAX_LIST_NESTING, ignored (WP1) */
#define GL_LOG_LISTMEM  0x800000u   /* a list that ran out of memory (WP1) */
#define GL_LOG_COPYCTX  0x1000000u  /* DrvCopyContext's one-time line (WP2, WP8) */
#define GL_LOG_LEVEL0   0x2000000u  /* level 0 given at another size drops the other levels (tex.c chain_alloc) */
#define GL_LOG_GENMIP   0x4000000u  /* the first CPU mipmap chain of a base level of 64 K texels or more (genmip.c) */
#define GL_LOG_PALMIP   0x8000000u  /* GL_GENERATE_MIPMAP on a colour index image: no levels generated (pal.c, G12) */
/* 0x10000000u .. 0x80000000u are free; the lead hands them out */

struct gl_drawable {
    struct gl_drawable_desc d;
    struct gl_bo color, zeta;       /* colour: the picture copies out read (at 1x also drawn into); zeta at ms */
    struct gl_bo msc, tmp;          /* forced FSAA (G11, fb.c): the multisampled colour buffer drawn into, the
                                     * 8x resolve's 2w x h intermediate; none at 1x */
    u32 ms, ms_x, ms_y;             /* samples a pixel (1, 2, 4, 8) and the block a pixel takes (core/msaa.h) */
    u32 app_ms;                     /* 1: the samples are the pixel format's (d.samples), GL sees them
                                     * (GL_SAMPLE_BUFFERS 1, GL_SAMPLES ms; docs/history/plans/msaa-plan.md P-D3); 0: none,
                                     * or the tab's forced FSAA below GL */
    u32 ms_dirty;                   /* drawn into since the last resolve into `color` (fb.c gl_fb_resolve) */
    u64 bytes;                      /* VRAM the buffers take */
    u32 format;                     /* NV_G80_SURFACE_FORMAT_* */
    u32 bpp;                        /* bytes a pixel */
    u32 last_seq;                   /* fence of the last kick that used the buffers */
    u32 swap_interval;              /* WGL_EXT_swap_control (fb.c), 1 at creation */
    u32 front_batch, front_cur;     /* the batch and the pushbuffer word at the last front present (fb.c) */
    u32 fresh;                      /* buffers not yet written: gl_fb_bind clears them once (fb.c) */
};

/* forced FSAA (G11, fb.c): the VRAM kept free beside a drawable's
 * multisampled buffers, for the textures the program loads after making
 * its window (gl_os.vram_free); a level that leaves less falls back */
#define GL_FSAA_RESERVE (128ull << 20)

/* a compiled fixed-function program in the code segments */
#define GL_MAX_DEFS   64
struct gl_prog {
    u8 used, stage;
    u32 batch;                      /* gl_scr.batch at its last use (draw.c still_used): its draws are in this one or the next few */
    u32 hash, keylen;
    u8 key[sizeof(struct ffvs_key) > sizeof(struct ffps_key) ? sizeof(struct ffvs_key) : sizeof(struct ffps_key)];
    u32 off;                        /* in its stage's code segment */
    struct sh_nv50_info info;       /* info.defs points at defs */
    struct sh_nv50_def defs[GL_MAX_DEFS];
};

/* who waits for a fence (gl_screen.st_site, the statistics' sites) */
enum { GL_WS_OTHER, GL_WS_RING, GL_WS_SWAP, GL_WS_FINISH, GL_WS_N };
/* the kicks glFinish looks back over for those not done (context.c) */
#define GL_KH_N 64u

struct gl_screen {
    struct gl_os os;
    int open, lost;
    struct pb *pb;
    struct gl_bo code, tls, stack, txc, cb, ring, staging;
    /* the read-back buffer: GL_STAGING_SIZE of system memory, cached for
     * the CPU, that M2MF writes what the CPU reads back (and reads what the
     * CPU merged, gl_fb_write_zs); handle 0 when the shell gave none (the
     * CPU then reads the VRAM staging buffer through BAR1). gl_rb_* */
    struct gl_bo rback;
    u32 last_seq;                   /* the last kick's fence */
    struct gl_context *owner;       /* the context whose state the channel has */
    struct gl_drawable *fb;         /* the drawable whose buffers are bound */
    u32 nctx, ndr;
    /* the vertex ring, in vertices */
    u32 ring_next;                  /* next free vertex */
    u32 ring_seq[GL_RING_SEGS];     /* fence of each segment's last use */
    u32 ring_used;                  /* segments written since the last kick */
    /* statistics (context.c's lines at a context's end): fences waited for
     * that had not passed and the microseconds spent in gl_os.wait, by who
     * asked (GL_WS_*); ring segments taken, and those whose own batch had
     * to be kicked first; command words kicked; what glFinish found */
    u32 st_wait[GL_WS_N];
    u64 st_wait_us[GL_WS_N];
    u32 st_seg, st_seg_kick, st_kicks, st_finish, st_draw_kicks;
    u32 st_site;                    /* who waits now (GL_WS_*) */
    u32 st_words_k, st_words;       /* command words kicked, in 1024s and the rest (gl_kick; a wrap of the
                                     * pushbuffer counts the unused words at its end too) */
    u32 st_ring_kb, st_ring_b;      /* ring bytes handed out (gl_ring_alloc: whole vertices, each copy's
                                     * alignment to 256 bytes) */
    u32 st_fin_unk_k, st_fin_unk;   /* at glFinish: words not kicked yet */
    u32 st_fin_busy, st_fin_busy_k, st_fin_busy_w;   /* ... kicked batches whose fence had not passed, and their words */
    u32 st_rb, st_rb_kb, st_rb_b;   /* read-backs (gl_rb_wait: bands the CPU read) and their bytes */
    u64 st_rb_us;                   /* ... the time from each band's wait to its data */
    u32 kick_cur, kick_ib;          /* the pushbuffer's cur and ib_put after the last kick (or the open) */
    struct { u32 seq, words; } kh[GL_KH_N];          /* the last kicks: fence and command words (glFinish's look) */
    u32 kh_next;                    /* kicks recorded */
    u32 ring_gen[GL_RING_SEGS];     /* bumped each time a segment is taken anew (its old contents go) */
    int vb_imm;                     /* the immediate layout's arrays are what the vertex fetch has bound */
    /* programs */
    struct gl_prog *progs;          /* PCACHE_PLACES */
    struct pcache pc;               /* their places and code (pushbuf/pcache.h) */
    u32 ncompiled, ndropped;
    const struct gl_prog *vp, *fp;  /* bound */
    /* the constant buffers (g3d.h G3D_CB_*) as the stream leaves them */
    u32 cb_shadow[4][G3D_CB_VS_USER_SIZE / 4];
    u8 cb_known[4];
    u32 cb_words[4];
    /* textures (tex.c) */
    u32 options;                    /* gl_os.options (GL_OPT_*) at gl_drv_open */
    u32 batch;                      /* kicks so far + 1: the batch being written */
    struct gl_tic_slot *tic;        /* GL_TIC_N */
    u32 tic_hand;                   /* where the next TIC entry is looked for */
    u16 *tic_used;                  /* the entries the batch being written binds */
    u32 ntic_used;
    u32 (*tsc_tab)[8];              /* GL_TSC_N entries as written */
    u32 ntsc, tsc_gen;
    s32 bound_tic[GL_TEX_UNITS], bound_tsc[GL_TEX_UNITS];   /* -1: unknown */
    int tex_flush;                  /* TIC/TSC entries or texels written since the last g3d_tex_flush */
    u32 aniso_force;                /* the driver's forced anisotropy (gl_os.aniso): 0, 2, 4, 8, 16 */
    u32 aniso_batch;                /* the batch it was last asked in */
    u32 taa_on;                     /* the driver's transparency antialiasing (gl_os.taa): 0 or 1 */
    u32 taa_batch;                  /* the batch it was last asked in */
    /* the texture units GL takes (gl_units: caps.c gl_caps_units, for the
     * options it was found for, units_for = options | GL_UNITS_FOUND) */
    u32 units, units_for;
    struct gl_dfree *dfree;
    u32 ndfree, capdfree;
    u32 ntex;                       /* texture objects alive */
    u32 pal_stamp;                  /* the last stamp a colour table took (pal.c; 1: gl_pal_init's) */
    /* logs */
    u8 stub_logged[GL_E_COUNT + GL_X_COUNT];   /* an entry not implemented was logged (gl_stub_hit) */
    u8 err_logged[GL_E_COUNT + GL_X_COUNT];    /* a GL error of the entry was logged (gl_error) */
    u64 cap_logged;                 /* glEnable of a cap not drawn yet: logged once (bit per cap) */
    u8 hint_logged;                 /* glHint of a mode gl/ does not follow: logged once (bit per target) */
};

extern struct gl_screen gl_scr;
extern struct gl_context *gl_cur;
/* the entry being served: its GL_E_* number, an extension entry's GL_E_COUNT
 * + GL_X_* (set by every generated entry, gen/gl_entries.c) */
extern u32 gl_entry_cur;

/* ------------------------------------------------------------ helpers */

void gl_log(const char *fmt, ...);
/* a tiny vsnprintf (%d %u %x %s %c %f, l ignored, width and '0' pad):
 * gl/ runs without a C runtime in the ICD */
u32  gl_vfmt(char *out, u32 size, const char *fmt, va_list ap);
u32  gl_fmt(char *out, u32 size, const char *fmt, ...);
void *gl_alloc(u32 bytes);
void gl_free(void *p);

/* records GL error e (2.5: the first since the last glGetError stays) and
 * logs the first error of each entry and process with the entry's name, so
 * that a game's log shows what it asked that gl/ refused (4.8) */
void gl_error(struct gl_context *c, GLenum e);
/* GL_INVALID_ENUM for an enumerated argument: the log line names the two
 * values (a parameter's name and its value, a target and a parameter) */
void gl_error_enum(struct gl_context *c, GLenum a, GLenum b);
/* gl_error whose log line also says why: the arguments or the state that
 * the rule refused, as fmt formats them (gl_vfmt) */
void gl_error_why(struct gl_context *c, GLenum e, const char *fmt, ...);
/* an entry gl/ does not implement: GL_INVALID_OPERATION and its name once
 * in the log; e is GL_E_* (a skeleton passes gl_entry_cur, so a derived
 * entry is named as the program called it) */
void gl_stub_hit(u32 e);
#define GL_OUTSIDE(c) do { if ((c)->in_begin) { gl_error_why((c), GL_INVALID_OPERATION, "between glBegin and glEnd"); return; } } while (0)

/* float maths without libm (the ICD has none) */
GLfloat gl_sqrtf(GLfloat x);
void gl_sincos(GLfloat rad, GLfloat *s, GLfloat *c);
/* x^y for x >= 0 (0^0 = 1), within a few units in the last place of a float */
GLfloat gl_powf(GLfloat x, GLfloat y);
static __inline GLfloat gl_clampf(GLfloat x) { return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x; }
static __inline u32 gl_fui(GLfloat f) { union { GLfloat f; u32 u; } x; x.f = f; return x.u; }
/* round(c * 255) of a colour clamped to [0, 1] */
static __inline GLubyte gl_ubyte(GLfloat f) { return (GLubyte)(gl_clampf(f) * 255.0f + 0.5f); }
/* a float given for an integer parameter, rounded to the nearest integer
 * (halves away from 0) and clamped to GLint's range, NaN 0 (GL 1.2.1
 * 3.6.1 for glPixelStoref, 3.6.3 for glPixelTransferf) */
static __inline GLint gl_round_param(GLfloat f)
{
    if (!(f == f)) return 0;
    if (f >= 2147483647.0f) return 2147483647;
    if (f <= -2147483648.0f) return (GLint)0x80000000u;
    return (GLint)(f < 0.0f ? (GLdouble)f - 0.5 : (GLdouble)f + 0.5);     /* in doubles: 0.49999997f + 0.5f is 1 */
}

/* GL 1.1 table 2.6: integer colour and normal components to floats */
#define GL_NUB(x) ((GLfloat)(x) / 255.0f)
#define GL_NB(x)  ((2.0f * (GLfloat)(x) + 1.0f) / 255.0f)
#define GL_NUS(x) ((GLfloat)(x) / 65535.0f)
#define GL_NS(x)  ((2.0f * (GLfloat)(x) + 1.0f) / 65535.0f)
#define GL_NUI(x) ((GLfloat)((GLdouble)(x) / 4294967295.0))
#define GL_NI(x)  ((GLfloat)((2.0 * (GLdouble)(x) + 1.0) / 4294967295.0))

/* ------------------------------------------------------------ the channel (context.c) */

/* statistics: add n to a count kept as 1024s and a remainder */
#define GL_STAT_ADD(k, r, n) do { u32 gl_stat_t = (r) + (u32)(n); (k) += gl_stat_t >> 10; (r) = gl_stat_t & 1023u; } while (0)

/* After a draw: hand the batch to the GPU once it has GL_KICK_WORDS of
 * commands, so that the GPU draws while the program makes the rest of its
 * frame; without it the frame's commands leave at the swap (or at a
 * glFinish, which then waits for the whole frame: Unreal Tournament 2003
 * calls it every frame, and its fly-by spent 48 % of the CPU's time in
 * that wait, docs/software.md). A build may set another for a comparison
 * (-DGL_KICK_WORDS=...; docs/history/plans/gl-perf-plan.md GP0, GP4) */
#ifndef GL_KICK_WORDS
#define GL_KICK_WORDS 4096u
#endif
void gl_draw_done(void);

/* kick everything emitted (the ring's segments get the fence) */
u32  gl_kick(void);
/* wait for fence seq; a timeout marks the screen lost (rule 7) */
int  gl_wait(u32 seq);
int  gl_idle(void);                 /* kick and wait */
/* Read-backs (design.md 3): where M2MF writes the CPU's copy of a band
 * (and reads it back from, gl_fb_write_zs): the read-back buffer in
 * system memory, else the VRAM staging buffer */
gpu_addr gl_rb_gpu(void);
/* the CPU's view of it once gl_rb_wait returned */
u8  *gl_rb_cpu(void);
/* after an M2MF copy of `bytes` into gl_rb_gpu was queued: kick, wait, the
 * statistics; gl_rb_cpu, or NULL when the channel is lost */
u8  *gl_rb_wait(u32 bytes);
/* after a 2D-engine copy of `bytes` into the VRAM staging buffer was
 * queued (the 2D engine writes system memory at 60 MB/s, docs/hw/2d.md
 * "Bandwidth"): GRAPH_SERIALIZE and an M2MF copy of them into the
 * read-back buffer, then gl_rb_wait; the staging buffer's bytes at the
 * returned address, NULL when the channel is lost */
const u8 *gl_staging_fetch(u32 bytes);
/* n vertices of the ring for the CPU to write: the first vertex's index,
 * *cpu its address; ~0u if the ring cannot give them (lost) */
u32  gl_ring_alloc(u32 n, void **cpu);
/* the ring segment a ring address lies in; mark it read by the batch being
 * written (so its fence covers that batch: a kick between an allocation and
 * the draw that reads it clears the mark) */
u32  gl_ring_seg(gpu_addr a);
void gl_ring_use(u32 seg);
/* `bytes` of the ring at a 256-byte aligned GPU address, for data the GPU
 * copies (texel uploads); NULL if the ring cannot give them (lost) */
void *gl_ring_bytes(u32 bytes, gpu_addr *gpu);

/* ------------------------------------------------------------ matrix.c */

void gl_mat_identity(struct gl_mat *m);
void gl_mat_mul(struct gl_mat *r, const struct gl_mat *a, const struct gl_mat *b);   /* r = a * b */
struct gl_mat *gl_mat_top(struct gl_context *c);
void gl_matrix_init(struct gl_context *c);

/* ------------------------------------------------------------ state.c, get.c, caps.c */

void gl_state_init(struct gl_context *c);
int  gl_cap_index(GLenum cap);      /* enum gl_cap, or -1 */
/* a glEnable flag; a per-unit one (GLC_UNIT_CAPS) of the active unit */
static __inline int gl_on(const struct gl_context *c, int cap)
{
    if (cap >= GLC_MAP1_COLOR_4) return (int)((c->st.eval_en >> (cap - GLC_MAP1_COLOR_4)) & 1);
    if ((GLC_UNIT_CAPS >> cap) & 1) return (int)((c->st.unit_en[c->active_unit] >> cap) & 1);
    return (int)((c->st.en >> cap) & 1);
}
static __inline int gl_unit_on(const struct gl_context *c, u32 unit, int cap)
{
    return (int)((c->st.unit_en[unit] >> cap) & 1);
}
static __inline int gl_any_unit_on(const struct gl_context *c, int cap)
{
    u32 u;
    for (u = 0; u < GL_TEX_UNITS; u++)
        if ((c->st.unit_en[u] >> cap) & 1) return 1;
    return 0;
}

struct gl_limit { GLenum pname; u32 n; GLfloat v[2]; const char *test; };
const struct gl_limit *gl_caps_limit(GLenum pname);
const GLubyte *gl_caps_string(GLenum name);
gl_proc gl_caps_get_proc(const char *name);
/* is the extension reported (an entry that takes its enums asks); under
 * GL_OPT_EXT_TEST also the implemented ones not reported yet (caps.c).
 * "GL_VERSION_1_2", "GL_VERSION_1_3" and "GL_VERSION_1_4" (glext.in's
 * column of the core entries) answer gl_caps_core(12), (13) and (14); names joined by
 * '|' (that column for an entry of both) answer whether any of them is */
int gl_caps_has_ext(const char *name);

/* GL's core is a cap by version (docs/history/plans/gl13-plan.md 3.1): version v
 * (11, 12, 13, 14) is in force when v <= caps.c's GL_CORE_REPORTED, the one
 * GL_VERSION names, or under GL_OPT_EXT_TEST when v <= GL_CORE_BUILT, the
 * one whose features are built (gl-gpu and the host tests run it before
 * it is reported: the rule of caps.c's pending[]). gl_drv_core (gl_drv.h)
 * is the highest version in force */
int gl_caps_core(u32 v);

/* the texture units GL takes and GL_MAX_TEXTURE_UNITS reports (2 to
 * GL_TEX_UNITS; docs/history/plans/gl14-plan.md WP9): caps.c's limit row (pending
 * under GL_OPT_EXT_TEST until its scene passes, rule 1), at most the
 * shell's gl_os.tex_units (gl32's GlTexUnits; 0: no bound). GL_TEXTUREi
 * from i = gl_units() on is GL_INVALID_ENUM (glActiveTexture,
 * glClientActiveTexture, glMultiTexCoord, the crossbar's sources); the
 * state of every unit is kept, units at and beyond it stay as initialised
 * (nothing reaches them). Found once for the options in force (the host
 * tests change them under a context) */
#define GL_UNITS_FOUND 0x80000000u
u32 gl_caps_units(void);
static __inline u32 gl_units(void)
{
    if (gl_scr.units_for != (gl_scr.options | GL_UNITS_FOUND)) {
        gl_scr.units = gl_caps_units();
        gl_scr.units_for = gl_scr.options | GL_UNITS_FOUND;
    }
    return gl_scr.units;
}

/* The features GL 1.2 and 1.3 make core, which an extension row reaches
 * already: an entry takes their enums while the row is reported or the
 * version is in force (docs/history/plans/gl13-plan.md 3.2) */
static __inline int gl_has_bgra(void)       /* GL_BGR, GL_BGRA (1.2 3.6.4) */
{
    return gl_caps_has_ext("GL_EXT_bgra") || gl_caps_core(12);
}
static __inline int gl_has_edge_clamp(void) /* GL_CLAMP_TO_EDGE (1.2 3.8.4) */
{
    return gl_caps_has_ext("GL_EXT_texture_edge_clamp") || gl_caps_core(12);
}
static __inline int gl_has_texlod(void)     /* GL_TEXTURE_BASE/MAX_LEVEL, GL_TEXTURE_MIN/MAX_LOD (1.2 3.8.3) */
{
    return gl_caps_has_ext("GL_SGIS_texture_lod") || gl_caps_core(12);
}
static __inline int gl_has_rescale(void)    /* GL_RESCALE_NORMAL (1.2 2.10.3) */
{
    return gl_caps_has_ext("GL_EXT_rescale_normal") || gl_caps_core(12);
}
static __inline int gl_has_range(void)      /* glDrawRangeElements (1.2 2.8) */
{
    return gl_caps_has_ext("GL_EXT_draw_range_elements") || gl_caps_core(12);
}
static __inline int gl_has_tex3d(void)      /* 3D textures (1.2 3.8.1, 3.8.2; GL_EXT_texture3D's names are its) */
{
    return gl_caps_has_ext("GL_EXT_texture3D") || gl_caps_core(12);
}
static __inline int gl_has_sepspec(void)    /* GL_LIGHT_MODEL_COLOR_CONTROL (1.2 2.13.1; its EXT row) */
{
    return gl_caps_has_ext("GL_EXT_separate_specular_color") || gl_caps_core(12);
}
static __inline int gl_has_mtex(void)       /* multitexture (1.3 2.7, 2.8, 2.10.2) */
{
    return gl_caps_has_ext("GL_ARB_multitexture") || gl_caps_core(13);
}
static __inline int gl_has_cube(void)       /* cube maps (1.3 3.8.6, 3.8.13) */
{
    return gl_caps_has_ext("GL_ARB_texture_cube_map") || gl_caps_core(13);
}
static __inline int gl_has_envadd(void)     /* GL_ADD (1.3 3.8.12) */
{
    return gl_caps_has_ext("GL_EXT_texture_env_add") || gl_caps_core(13);
}
static __inline int gl_has_combine(void)    /* GL_COMBINE (1.3 3.8.12; the ARB operand set) */
{
    return gl_caps_has_ext("GL_EXT_texture_env_combine") || gl_caps_has_ext("GL_ARB_texture_env_combine") ||
           gl_caps_core(13);
}
static __inline int gl_has_dot3(void)       /* GL_DOT3_RGB, GL_DOT3_RGBA (1.3 3.8.12; GL_ARB_texture_env_dot3) */
{
    return gl_caps_has_ext("GL_ARB_texture_env_dot3") || gl_caps_core(13);
}
static __inline int gl_has_border_clamp(void)   /* GL_CLAMP_TO_BORDER (1.3 3.8.5; GL_ARB_texture_border_clamp) */
{
    return gl_caps_has_ext("GL_ARB_texture_border_clamp") || gl_caps_core(13);
}
/* S3TC (docs/history/plans/s3tc-plan.md 2, 3.5), an extension's row each, whatever
 * the version: the four formats of GL_EXT_texture_compression_s3tc (its
 * rows of texcomp.c's table, and the generic RGB and RGBA formats
 * becoming two of them, D2), GL_S3_s3tc's four names (aliases of two
 * rows, D3); GL_ARB_texture_compression's row only hands out the seven
 * ARB entry names (glext.in): its enums are GL 1.3's, in force by version */
static __inline int gl_has_s3tc(void)
{
    return gl_caps_has_ext("GL_EXT_texture_compression_s3tc");
}
static __inline int gl_has_s3names(void)
{
    return gl_caps_has_ext("GL_S3_s3tc");
}
static __inline int gl_has_tc_arb(void)
{
    return gl_caps_has_ext("GL_ARB_texture_compression");
}
/* The features GL 1.4 makes core (docs/history/plans/gl14-plan.md 2, D15): each is
 * in force while one of its extension rows is reported (a pending one under
 * GL_OPT_EXT_TEST) or version 14 is; GL_SGIX_shadow's names by its row
 * alone, the texture object's LOD bias (3.8.8, no extension) by version
 * only (gl_caps_core(14)). None of the rows is reported before its package
 * built it and its scene passed: nothing changes at 1.3 */
static __inline int gl_has_blend_color(void)    /* glBlendColor, the four constant factors (1.4 4.1.7) */
{
    return gl_caps_has_ext("GL_EXT_blend_color") || gl_caps_core(14);
}
static __inline int gl_has_blend_minmax(void)   /* glBlendEquation's GL_MIN, GL_MAX (1.4 4.1.7) */
{
    return gl_caps_has_ext("GL_EXT_blend_minmax") || gl_caps_core(14);
}
static __inline int gl_has_blend_subtract(void) /* GL_FUNC_SUBTRACT, GL_FUNC_REVERSE_SUBTRACT (1.4 4.1.7) */
{
    return gl_caps_has_ext("GL_EXT_blend_subtract") || gl_caps_core(14);
}
static __inline int gl_has_blend_fsep(void)     /* glBlendFuncSeparate (1.4 4.1.7) */
{
    return gl_caps_has_ext("GL_EXT_blend_func_separate") || gl_caps_core(14);
}
static __inline int gl_has_blend_square(void)   /* the colour factors on their own side (1.4 4.1.7, table 4.1) */
{
    return gl_caps_has_ext("GL_NV_blend_square") || gl_caps_core(14);
}
static __inline int gl_has_stencil_wrap(void)   /* GL_INCR_WRAP, GL_DECR_WRAP (1.4 4.1.5) */
{
    return gl_caps_has_ext("GL_EXT_stencil_wrap") || gl_caps_core(14);
}
static __inline int gl_has_mirror(void)         /* GL_MIRRORED_REPEAT (1.4 3.8.7) */
{
    return gl_caps_has_ext("GL_ARB_texture_mirrored_repeat") || gl_caps_has_ext("GL_IBM_texture_mirrored_repeat") ||
           gl_caps_core(14);
}
static __inline int gl_has_crossbar(void)       /* GL_TEXTUREn as a source under GL_COMBINE (1.4 3.8.13) */
{
    return gl_caps_has_ext("GL_ARB_texture_env_crossbar") || gl_caps_core(14);
}
static __inline int gl_has_window_pos(void)     /* glWindowPos (1.4 2.12) */
{
    return gl_caps_has_ext("GL_ARB_window_pos") || gl_caps_core(14);
}
static __inline int gl_has_multidraw(void)      /* glMultiDrawArrays, glMultiDrawElements (1.4 2.8) */
{
    return gl_caps_has_ext("GL_EXT_multi_draw_arrays") || gl_caps_core(14);
}
static __inline int gl_has_point_param(void)    /* glPointParameter (1.4 3.3) */
{
    return gl_caps_has_ext("GL_ARB_point_parameters") || gl_caps_has_ext("GL_EXT_point_parameters") ||
           gl_caps_core(14);
}
static __inline int gl_has_scolor(void)         /* the secondary colour, GL_COLOR_SUM (1.4 2.7, 2.8, 3.9) */
{
    return gl_caps_has_ext("GL_EXT_secondary_color") || gl_caps_core(14);
}
static __inline int gl_has_fogcoord(void)       /* the fog coordinate (1.4 2.7, 2.8, 3.10) */
{
    return gl_caps_has_ext("GL_EXT_fog_coord") || gl_caps_core(14);
}
static __inline int gl_has_genmip(void)         /* GL_GENERATE_MIPMAP and its hint (1.4 3.8.8, 5.6) */
{
    return gl_caps_has_ext("GL_SGIS_generate_mipmap") || gl_caps_core(14);
}
static __inline int gl_has_depth_tex(void)      /* the depth formats, GL_DEPTH_TEXTURE_MODE (1.4 3.8.1, 3.8.13) */
{
    return gl_caps_has_ext("GL_ARB_depth_texture") || gl_caps_has_ext("GL_SGIX_depth_texture") || gl_caps_core(14);
}
static __inline int gl_has_shadow(void)         /* GL_TEXTURE_COMPARE_MODE, _FUNC (1.4 3.8.14) */
{
    return gl_caps_has_ext("GL_ARB_shadow") || gl_caps_core(14);
}
static __inline int gl_has_sgix_shadow(void)    /* GL_TEXTURE_COMPARE_SGIX, _OPERATOR_SGIX (WP7): its row alone */
{
    return gl_caps_has_ext("GL_SGIX_shadow");
}
/* 8-bit paletted textures (docs/history/plans/paletted.md 3.3; pal.c): the colour
 * index formats, the tables and their entries by GL_EXT_paletted_texture's
 * row, the shared table and its enable by GL_EXT_shared_texture_palette's
 * (which needs the first). Both rows are in force only while the registry
 * switch PalTextures is on (GL_OPT_PAL; caps.c) */
static __inline int gl_has_paltex(void)
{
    return gl_caps_has_ext("GL_EXT_paletted_texture");
}
static __inline int gl_has_shpal(void)
{
    return gl_caps_has_ext("GL_EXT_shared_texture_palette") && gl_has_paltex();
}
/* the texture unit's LOD bias (1.4 3.8.8, GL_TEXTURE_FILTER_CONTROL), a
 * feature of 1.4 whose row is reported since G18 */
static __inline int gl_has_lod_bias(void)
{
    return gl_caps_has_ext("GL_EXT_texture_lod_bias") || gl_caps_core(14);
}

/* a glGet value (get.c and the getters below): n values and how integer
 * queries convert them (6.1.2) */
#define GL_K_INT   0u                   /* rounded to the nearest integer */
#define GL_K_COLOR 1u                   /* [-1, 1] mapped onto the whole integer range */
#define GL_K_ENUM  2u                   /* an enum, a mask or a boolean: exact */
struct gl_val {
    u32 n, kind;
    GLdouble v[16];
};
static __inline void gl_set1(struct gl_val *r, u32 kind, GLdouble a)
{
    r->n = 1;
    r->kind = kind;
    r->v[0] = a;
}
static __inline void gl_set4(struct gl_val *r, u32 kind, GLdouble a, GLdouble b, GLdouble c, GLdouble d)
{
    r->n = 4;
    r->kind = kind;
    r->v[0] = a; r->v[1] = b; r->v[2] = c; r->v[3] = d;
}

/* ------------------------------------------------------------ the GL 1.1 completion's hooks */

/* docs/history/plans/gl11-plan.md 3.3: what the packages' files give the rest of
 * gl/, each a skeleton (no effect, or 0) until its package builds it.
 *
 * Getters: get.c's query asks them in this order after its own values and
 * caps.c's limits; each answers the values of its own state (1, r set) or
 * 0. None answers a limit (GL_MAX_*: caps.c only, rule 1). */
int  gl_list_get(struct gl_context *c, GLenum pname, struct gl_val *r);    /* list.c: GL_LIST_BASE, _INDEX, _MODE */
int  gl_attrib_get(struct gl_context *c, GLenum pname, struct gl_val *r);  /* attrib.c: the stacks' depths */
int  gl_pixel_get(struct gl_context *c, GLenum pname, struct gl_val *r);   /* pixel.c: transfer, the maps' sizes,
                                                                             * zoom (pixel store: get.c) */
int  gl_rpos_get(struct gl_context *c, GLenum pname, struct gl_val *r);    /* rpos.c: GL_CURRENT_RASTER_* */
int  gl_raster_get(struct gl_context *c, GLenum pname, struct gl_val *r);  /* state.c: stipples, logic op, edge flag */
int  gl_teximage_get(struct gl_context *c, GLenum pname, struct gl_val *r);/* teximage.c: GL_TEXTURE_BINDING_1D, _3D */
int  gl_eval_get(struct gl_context *c, GLenum pname, struct gl_val *r);    /* eval.c: the grids */
int  gl_select_get(struct gl_context *c, GLenum pname, struct gl_val *r);  /* select.c: render mode, name stack,
                                                                             * buffers' sizes and type */
int  gl_index_get(struct gl_context *c, GLenum pname, struct gl_val *r);   /* index.c: GL_CURRENT_INDEX, GL_INDEX_* */
int  gl_accum_get(struct gl_context *c, GLenum pname, struct gl_val *r);   /* accum.c: GL_ACCUM_* */
int  gl_texcomp_get(struct gl_context *c, GLenum pname, struct gl_val *r); /* texcomp.c: GL_NUM_COMPRESSED_TEXTURE_FORMATS,
                                                                             * GL_COMPRESSED_TEXTURE_FORMATS (GL 1.3) */

/* A context's own memory of the packages (context.c gl_drv_context_create
 * and _destroy): list.c's names and lists; at the end, before the
 * textures go, attrib.c's stacks, pixel.c's scratch texture and maps,
 * eval.c's control points. init: 0, or non-zero (no memory: no context). */
int  gl_list_context_init(struct gl_context *c);
void gl_list_context_fini(struct gl_context *c);
void gl_attrib_context_fini(struct gl_context *c);
void gl_pixel_context_fini(struct gl_context *c);
void gl_eval_context_fini(struct gl_context *c);
/* DrvShareLists (gl_drv_share, context.c): after tex.c shared b's texture
 * names with a's, list.c shares the lists the same way; 0, or non-zero
 * (refused: b has lists of its own) */
int  gl_tex_share(struct gl_context *a, struct gl_context *b);
int  gl_list_share(struct gl_context *a, struct gl_context *b);
/* the display lists in c's namespace (gl_drv_share refuses before it shares anything) */
u32  gl_list_count(const struct gl_context *c);

/* Selection and feedback (select.c, WP7): while c->render_mode is not
 * GL_RENDER nothing reaches the channel; every draw hands its primitives
 * over instead. gl_draw_vertices (draw.c) passes the vertices of one
 * primitive of type prim as it would draw them (glBegin takes the wide
 * layout in these modes: imm.c); an array draw (arrays.c draw) passes its
 * arguments (idx NULL: vertices first .. first + count - 1; itype
 * GL_UNSIGNED_BYTE/SHORT/INT otherwise) before anything else, so
 * select.c assembles the elements through gl_arr_element. glBitmap,
 * glDrawPixels and glCopyPixels (drawpix.c) pass their token
 * (GL_BITMAP_TOKEN, GL_DRAW_PIXEL_TOKEN, GL_COPY_PIXEL_TOKEN) and the
 * current raster position. */
void gl_select_draw(struct gl_context *c, GLenum prim, const void *v, u32 n, u32 layout);
void gl_select_arrays(struct gl_context *c, GLenum mode, u32 count, GLenum itype, const void *idx, u32 first);
void gl_select_pixels(struct gl_context *c, GLenum token);
/* glRasterPos (rpos.c), after it set c->rpos: a valid position is a hit in selection (5.2) */
void gl_select_rpos(struct gl_context *c);
/* glGetPointerv of GL_SELECTION_BUFFER_POINTER or GL_FEEDBACK_BUFFER_POINTER (arrays.c) */
GLvoid *gl_select_pointer(struct gl_context *c, GLenum pname);

/* One element of the enabled client arrays as floats (arrays.c; for
 * lists, selection and feedback): 2.8's order of glArrayElement without
 * its effect on the current values */
struct gl_arr_elem {
    u32 has;                        /* 1 << enum gl_arr: the arrays enabled (the others' fields are not set) */
    GLfloat pos[4];                 /* as given, w not divided ((x, y, 0, 1) for two components) */
    GLfloat color[4];               /* normalised as glColor does (table 2.6), not clamped */
    GLfloat normal[3];              /* normalised as glNormal does */
    GLfloat index;
    GLboolean edge;
    GLfloat tc[GL_TEX_UNITS][4];    /* (s, t, r, q), (s, 0, 0, 1) for one component */
    GLfloat scolor[4];              /* GL 1.4: the secondary colour normalised as glSecondaryColor does, not
                                     * clamped, alpha 1 */
    GLfloat fog;                    /* GL 1.4: the fog coordinate as given */
};
void gl_arr_element(const struct gl_context *c, u32 i, struct gl_arr_elem *out);

/* The CPU's vertex pipeline (swtnl.c, WP7a; for glRasterPos, selection
 * and feedback): one vertex through GL's transform (2.10), lighting
 * (2.13, both faces), coordinate generation (2.10.4) and the texture
 * matrices, as the generated vertex program computes them (ffmap.c,
 * shader/frontend/ffvs.c), then the clipping of 2.11 and the viewport. */
struct gl_tnl_in {
    GLfloat pos[4];                 /* object coordinates (x, y, z, w) */
    GLfloat color[4];               /* as given (the lit colour is clamped, 2.13.6) */
    GLfloat normal[3];
    GLfloat tc[GL_TEX_UNITS][4];
    GLfloat scolor[4];              /* GL 1.4's secondary colour as given (2.7) */
    GLfloat fog;                    /* GL 1.4's fog coordinate (2.7) */
};
struct gl_tnl_out {
    GLfloat eye[4], clip[4];        /* eye and clip coordinates */
    GLfloat color[2][4];            /* the front and the back (primary) colour, clamped; without two-sided
                                     * lighting the back one is the front one. Under
                                     * GL_SEPARATE_SPECULAR_COLOR without the specular term (1.2 2.13.1) */
    GLfloat spec[2][4];             /* the front and the back secondary colour, clamped: under lighting the
                                     * specular term with GL_SEPARATE_SPECULAR_COLOR, else 0, alpha 0;
                                     * without lighting the input's (GL 1.4 2.13.1), alpha too */
    GLfloat tc[GL_TEX_UNITS][4];    /* after generation and the texture matrix, of every unit (also one
                                     * that samples nothing: 2.12's raster coordinates) */
    GLfloat dist;                   /* the fog distance by GL_FOG_DISTANCE_MODE_NV, GL 1.1's |z_eye| by
                                     * default; the input's fog coordinate under GL 1.4's
                                     * GL_FOG_COORDINATE source (3.10, 2.12) (fog, GL_CURRENT_RASTER_DISTANCE) */
    GLfloat win[4];                 /* window x, y (GL's: the origin lower left), z in the depth range, and
                                     * the clip w; 0 while the vertex is outside the view volume */
    u32 clipmask;                   /* GL_TNL_CLIP_*: the planes the vertex is outside of; 0: inside */
    u8 edge;                        /* the edge from this vertex to the next is a boundary edge (2.6.2):
                                     * 1 from gl_tnl_vertex, the caller's to change; kept by the clipping,
                                     * whose new edges along a plane are boundary edges (2.13.8) */
};
/* gl_tnl_out.clipmask: bit p is plane p; the view volume -w <= x, x <= w,
 * -w <= y, y <= w, -w <= z, z <= w, then the enabled glClipPlane planes */
#define GL_TNL_CLIP_VIEW     0x03fu
#define GL_TNL_CLIP_USER(k)  (0x040u << (k))
#define GL_TNL_CLIP_PLANES   (6 + GL_CLIP_PLANES)
/* in: a vertex at the origin with the current colour, normal and
 * coordinates; the same with the attributes of an element of the enabled
 * arrays (gl_arr_element); a vertex of the immediate layouts (struct
 * gl_vtx with the current normal, secondary colour, fog coordinate and
 * the current coordinates of the units beyond its two; or a whole struct
 * gl_vtxw for either wide layout) */
void gl_tnl_in_current(const struct gl_context *c, struct gl_tnl_in *in);
void gl_tnl_in_elem(const struct gl_context *c, const struct gl_arr_elem *e, struct gl_tnl_in *in);
void gl_tnl_in_imm(const struct gl_context *c, const void *v, u32 layout, struct gl_tnl_in *in);
/* the whole vertex; and its position alone (eye, clip, clipmask, win; the
 * other fields zero, edge 1), which is all selection reads */
void gl_tnl_vertex(struct gl_context *c, const struct gl_tnl_in *in, struct gl_tnl_out *out);
void gl_tnl_position(const struct gl_context *c, const GLfloat *pos, struct gl_tnl_out *out);
/* Clipping against the view volume and the enabled clip planes (2.11; a
 * point is clipped by its clipmask alone). Every attribute of a new vertex
 * is interpolated in clip space (2.13.8); the vertices left have clipmask
 * 0 and their window coordinates.
 * A line a-b: 0 if nothing of it is inside, else 1 with a and b its ends.
 * A polygon of n vertices in v: the number of vertices left in v, 0 if
 * nothing is inside. v and tmp each have room for cap vertices; n +
 * GL_TNL_CLIP_PLANES is enough for a convex polygon (what GL requires of a
 * polygon); vertices beyond cap are dropped.
 * flat: NULL, or under GL_FLAT the primitive's provoking vertex (2.13.7;
 * it may be one of the vertices passed): every vertex left then has its
 * two colours instead of interpolated ones.
 * A primitive with a coordinate that is not a number is dropped (0). */
int  gl_tnl_clip_line(const struct gl_context *c, struct gl_tnl_out *a, struct gl_tnl_out *b,
                      const struct gl_tnl_out *flat);
u32  gl_tnl_clip_poly(const struct gl_context *c, struct gl_tnl_out *v, u32 n, struct gl_tnl_out *tmp, u32 cap,
                      const struct gl_tnl_out *flat);
/* is the polygon of n clipped vertices front facing: the sign of its
 * window area (2.13.1's equation 2.6) by glFrontFace (3.5.1); `area`, if
 * not NULL, gets the area as GL counts it (positive: counter-clockwise) */
int  gl_tnl_front(const struct gl_context *c, const struct gl_tnl_out *v, u32 n, GLfloat *area);

/* ------------------------------------------------------------ pixel.c: the pixel core (WP3) */

/* glPixelStoref's value as glPixelStorei takes it (1.2.1 3.6.1): a boolean
 * parameter's GL_TRUE for any value but 0, an integer's rounded to the
 * nearest (gl_round_param); the generated entry calls it */
GLint gl_px_store_param(GLenum pname, GLfloat param);

/* A pixel rectangle in client memory (3.6.3, 4.3.2) under a pixel store
 * (c->unpack for what the program gives, c->pack for what it gets):
 * the bytes of an element of `type` (0: GL_BITMAP, or no type), the
 * elements of a group of `format` (the colour formats, GL_BGR(A)_EXT
 * whether or not the extension is reported, GL_COLOR_INDEX,
 * GL_STENCIL_INDEX, GL_DEPTH_COMPONENT; 0: no format), the bytes from one
 * row to the next, and the first element of row `row` (0: the first in
 * memory, the lowest) after the skips; *bit (may be NULL) is the first
 * bit's number in that byte for GL_BITMAP, else 0 */
u32  gl_px_esize(GLenum type);
u32  gl_px_ncomp(GLenum format);
u32  gl_px_stride(const struct gl_pixelstore *ps, u32 w, GLenum format, GLenum type);
const u8 *gl_px_row(const struct gl_pixelstore *ps, u32 w, u32 h, GLenum format, GLenum type, const GLvoid *pixels,
                    u32 row, u32 *bit);
/* GL 1.2's packed types (1.2.1 3.6.4, table 3.8; docs/history/plans/gl13-plan.md
 * WP1): the fields of one (3, 4; 0: not a packed type), whatever version
 * is in force; the elements of a group (1 for a packed type, else the
 * format's components; 0: no format) and its bytes (not for GL_BITMAP);
 * the error a format and type pair has beyond what their own names tell
 * (GL_INVALID_ENUM: a packed type before GL 1.2 is in force,
 * GL_INVALID_OPERATION: one whose fields are not the format's
 * components; GL_NO_ERROR for every other type), and the same raised
 * (0) or not (1). Every image command asks gl_px_type_ok after its own
 * checks of the two names */
u32  gl_px_packed(GLenum type);
u32  gl_px_nelem(GLenum format, GLenum type);
u32  gl_px_gsize(GLenum format, GLenum type);
GLenum gl_px_type_error(GLenum format, GLenum type);
int  gl_px_type_ok(struct gl_context *c, GLenum format, GLenum type);
/* row `row` of image `img` of a three-dimensional image of w x h groups
 * (GL 1.2 3.8.1, 4.3.2): the images `image height` rows apart (h when
 * not positive), the first after `skip images` images; gl_px_row is its
 * image 0 without the two image fields (1D and 2D images ignore them) */
const u8 *gl_px_row3(const struct gl_pixelstore *ps, u32 w, u32 h, GLenum format, GLenum type, const GLvoid *pixels,
                     u32 img, u32 row, u32 *bit);
/* GL's initial pixel store (alignment 4, nothing else), and an image
 * copied out of client memory into the layout that store reads: rows of
 * the width, no skips, bytes in the host's order, bits from the highest
 * (what a display list keeps and replays under gl_px_store_default) */
void gl_px_store_default(struct gl_pixelstore *ps);
u32  gl_px_image_bytes(u32 w, u32 h, GLenum format, GLenum type);
void gl_px_copy_image(const struct gl_pixelstore *ps, u32 w, u32 h, GLenum format, GLenum type, const GLvoid *src,
                      u8 *dst);

/* Rows. `src`/`dst` is a row's first element (gl_px_row), `bit` its first
 * bit for GL_BITMAP (else 0), w the groups. Flags: */
#define GL_PX_XFER     1u           /* apply the pixel transfer operations (3.6.3, 4.3.2) */
#define GL_PX_STENCIL  2u           /* indices are stencil indices (S_TO_S under GL_MAP_STENCIL), not colour indices */
#define GL_PX_TO_RGBA  4u           /* (pixel.c's own: colour indices on their way to the I_TO_x maps) */
/* the colour transfer state changes nothing (scales 1, biases 0, no
 * GL_MAP_COLOR): the byte forms below then copy unsigned bytes */
int  gl_px_color_identity(const struct gl_context *c);
/* a row of a colour format, or of GL_COLOR_INDEX through the I_TO_R, _G,
 * _B, _A maps, as RGBA floats (not clamped) or bytes (clamped) */
void gl_px_unpack_rgba(const struct gl_context *c, const struct gl_pixelstore *ps, GLenum format, GLenum type,
                       const u8 *src, u32 bit, u32 w, GLfloat *rgba, u32 flags);
void gl_px_unpack_rgba8(const struct gl_context *c, const struct gl_pixelstore *ps, GLenum format, GLenum type,
                        const u8 *src, u32 bit, u32 w, GLubyte *rgba, u32 flags);
/* a row of indices (any type, GL_BITMAP too) as unsigned integers, of depths as floats in [0, 1] */
void gl_px_unpack_index(const struct gl_context *c, const struct gl_pixelstore *ps, GLenum type, const u8 *src, u32 bit,
                        u32 w, GLuint *idx, u32 flags);
void gl_px_unpack_depth(const struct gl_context *c, const struct gl_pixelstore *ps, GLenum type, const u8 *src, u32 w,
                        GLfloat *z, u32 flags);
/* the other way (glReadPixels, glGetTexImage): RGBA to a colour format
 * (luminance = R + G + B, every component clamped), indices, depths */
void gl_px_pack_rgba(const struct gl_context *c, const struct gl_pixelstore *ps, GLenum format, GLenum type,
                     const GLfloat *rgba, u32 w, u8 *dst, u32 flags);
void gl_px_pack_rgba8(const struct gl_context *c, const struct gl_pixelstore *ps, GLenum format, GLenum type,
                      const GLubyte *rgba, u32 w, u8 *dst, u32 flags);
void gl_px_pack_index(const struct gl_context *c, const struct gl_pixelstore *ps, GLenum type, const GLuint *idx, u32 w,
                      u8 *dst, u32 bit, u32 flags);
void gl_px_pack_depth(const struct gl_context *c, const struct gl_pixelstore *ps, GLenum type, const GLfloat *z, u32 w,
                      u8 *dst, u32 flags);

/* ------------------------------------------------------------ meta.c: drawing in window coordinates (WP3) */

/* What gl_meta_begin saves and gl_meta_end puts back */
struct gl_meta {
    struct gl_state st;
    struct gl_mat mv, proj, tex[GL_TEX_UNITS];
    struct gl_texobj *bound0;
    GLenum env_mode0;
    GLfloat lod_bias0;
    u32 flags;
    GLfloat dist;
    GLubyte scol[4];                /* the quads' secondary colour (GL 1.4 3.9): gl_meta_begin's 0, glBitmap's
                                     * the raster secondary colour (3.7) */
};
#define GL_META_TEX 1u              /* unit 0 samples `tex` with GL_REPLACE, the other units are off */
/* From here to gl_meta_end a vertex (x, y) is window position (x, y) at
 * window depth z and eye distance dist (fog; also its fog coordinate, GL
 * 1.4's 3.6.4 and 3.7: the raster distance), whatever the program's
 * matrices, viewport and depth range are; lighting, coordinate
 * generation, texture matrices, clip planes, culling, polygon modes,
 * offset, stipple and smoothing are off; the tests, blending, masks, fog
 * and (without GL_META_TEX) the texture units stay the program's. The
 * caller may change c->st further before its first draw (a clear's masks
 * and tests); gl_meta_end restores everything. No entry that reads or
 * keeps state may run in between. */
void gl_meta_begin(struct gl_context *c, struct gl_meta *m, u32 flags, struct gl_texobj *tex, GLfloat z, GLfloat dist);
void gl_meta_end(struct gl_context *c, struct gl_meta *m);
/* a vertex of the wide layout at window (x, y) with colour col (RGBA
 * bytes), each unit's coordinates tc[unit] (NULL: (0, 0, 0, 1)), the
 * secondary colour m->scol and the fog coordinate dist */
void gl_meta_vertex(const struct gl_meta *m, struct gl_vtxw *v, GLfloat x, GLfloat y, const GLubyte *col,
                    const GLfloat (*tc)[4]);
/* draws n vertices (4 a quad) in the wide or the wide4 layout, as the
 * state reads (gl_wide_layout); qmask: the units whose q is not 1 */
void gl_meta_quads(struct gl_context *c, const struct gl_vtxw *v, u32 n, u32 qmask);
/* one quad over the window rectangle [x0, x1) x [y0, y1) in colour col */
void gl_meta_rect(struct gl_context *c, const struct gl_meta *m, GLfloat x0, GLfloat y0, GLfloat x1, GLfloat y1,
                  const GLubyte *col);

/* ------------------------------------------------------------ fb.c */

int  gl_fb_alloc(struct gl_drawable *dr, u32 w, u32 h);
void gl_fb_free(struct gl_drawable *dr);
void gl_fb_bind(struct gl_drawable *dr);   /* targets and zeta on the channel */
/* forced FSAA: the multisampled colour buffer resolved into the
 * drawable's single-sampled one if something was drawn since the last
 * time; nothing at 1x */
void gl_fb_resolve(struct gl_drawable *dr);
/* glFlush/glFinish while the draw buffer is the front one: shows the
 * drawable through the shell's hook if something was sent since the last
 * time, and kicks; 1: done, everything is kicked; 0: not the front buffer
 * (or no hook): the caller kicks */
int  gl_fb_front(struct gl_context *c);
/* for drawpix.c: the window rectangle (x, y, w, h) as w * h RGBA groups
 * (glReadPixels' colours before the transfer operations), its depths
 * (z, may be NULL) and stencil indices (s, may be NULL), row y first;
 * what lies outside the drawable is 0. 0, or non-zero (lost, no memory) */
int  gl_fb_read_rgba(struct gl_context *c, GLint x, GLint y, u32 w, u32 h, GLubyte *rgba);
int  gl_fb_read_zs(struct gl_context *c, GLint x, GLint y, u32 w, u32 h, GLfloat *z, GLubyte *s);
/* Depths (depth != 0) or stencil indices written into the window box
 * [x0, x1) x [y0, y1) by read-modify-write (the plan's D2) under the
 * scissor, the depth test and mask (stencil: the write mask). `row`
 * gives the values of columns x0 .. x0 + n - 1 of GL row gy: z[k] or
 * s[k], and have[k] non-zero where there is one */
typedef void gl_fb_zs_row(void *ctx, GLint gy, GLint x0, u32 n, GLfloat *z, GLubyte *s, GLubyte *have);
void gl_fb_write_zs(struct gl_context *c, GLint x0, GLint y0, GLint x1, GLint y1, int depth, gl_fb_zs_row *row, void *ctx);
/* WGL_EXT_swap_control's functions (caps.c hands them out) */
int GLAPIENTRY gl_wglSwapIntervalEXT(int interval);
int GLAPIENTRY gl_wglGetSwapIntervalEXT(void);

/* ------------------------------------------------------------ draw.c */

/* everything a draw needs on the channel; 0: nothing to draw into */
int  gl_validate(struct gl_context *c);
/* the vertices of one primitive of type prim (GL_POINTS..GL_POLYGON): n
 * of the compact layout (struct gl_vtx), or whole wide vertices (struct
 * gl_vtxw) of which the ring takes the layout's part (GL_LAYOUT_WIDE:
 * units 0 and 1, GL_LAYOUT_WIDE4: all) */
void gl_draw_vertices(struct gl_context *c, GLenum prim, const void *v, u32 n, u32 layout);
/* ... with an edge flag a vertex (edge[i] 0 or 1; NULL: all TRUE), drawn
 * when gl_edges_drawn says they matter (WP5) */
void gl_draw_vertices_ef(struct gl_context *c, GLenum prim, const void *v, u32 n, u32 layout, const u8 *edge);
/* edge flags change what primitive type prim draws: GL_TRIANGLES,
 * GL_QUADS, GL_POLYGON with a polygon mode that is not GL_FILL (2.6.2,
 * 3.5.4) */
int  gl_edges_drawn(const struct gl_context *c, GLenum prim);
/* inside VERTEX_BEGIN_GL .. VERTEX_END_GL: n vertices as inline indices
 * (base + i, or idx[i] when idx is not NULL), with EDGEFLAG between the
 * runs of equal flags (edge NULL: none); EDGEFLAG is 1 again at the end */
void gl_emit_edge_runs(u32 base, const u32 *idx, const u8 *edge, u32 n);
/* the vertices of whole primitives of type prim among n (2.6.1: an
 * incomplete one is ignored) */
u32  gl_whole(GLenum prim, u32 n);

/* ------------------------------------------------------------ imm.c, arrays.c */

/* room for n vertices in c->vbuf; 0, or non-zero (logged: more than one
 * ring segment of the layout c->imm_wide, or no memory) */
int  gl_vbuf_reserve(struct gl_context *c, u32 n);
/* the wide layout a draw of whole wide vertices takes (meta.c, drawpix.c):
 * GL_LAYOUT_WIDE4 where a unit beyond the first two may sample, else
 * GL_LAYOUT_WIDE */
u32  gl_wide_layout(const struct gl_context *c);
void gl_arrays_init(struct gl_context *c);
/* glIsEnabled of a client array (GL_VERTEX_ARRAY, ...): 0 if `a` is none */
int  gl_client_enabled(const struct gl_context *c, GLenum a, GLboolean *on);
/* glGet of the vertex array state (table 6.6) and the lock: 0 if pname is none of it */
int  gl_array_query(const struct gl_context *c, GLenum pname, GLint *v);
/* the current texture coordinates of unit u (MultiTexCoord; TexCoord is unit 0) */
void gl_set_texcoord(struct gl_context *c, u32 u, GLfloat s, GLfloat t, GLfloat r, GLfloat q);

/* ------------------------------------------------------------ hwstate.c */

void gl_hw_emit(struct gl_context *c, u32 dirty);
/* transparency antialiasing (docs/history/plans/transparency-aa-plan.md, core/msaa.h
 * nv50_taa) for the context's state now: NV50_TAA_TEST (the alpha test
 * as the application set it), NV50_TAA_A2C with or without
 * NV50_TAA_SHARPEN, or 0 */
u32  gl_hw_taa(const struct gl_context *c);
/* The sharpened alpha (core/msaa.h nv50_taa_sharp_*): when the decision takes
 * the draw with NV50_TAA_SHARPEN, the width | the smallest 8-bit alpha
 * the test passes (nv50_taa_pass8) << 8 the pixel program sharpens its
 * alpha with (ffmap.c into
 * the key's a2c fields), else 0. gl_validate compares it with
 * c->taa_sharp before it picks the programs */
u32  gl_hw_taa_sharp(const struct gl_context *c);
/* gl_os.taa asked once a batch; a change marks the context's GL_D_ZSA
 * and GL_D_MS (gl_validate) */
void gl_hw_taa_poll(struct gl_context *c);
/* the MSAA_MASK the context's state gives (hwstate.c's GL_D_MS group):
 * glSampleCoverage's mask while multisampling is in effect with
 * GL_SAMPLE_COVERAGE on, else every sample (0xffff) */
u32  gl_hw_sample_mask(const struct gl_context *c);
/* glSampleCoverage's mask at `samples` (docs/history/plans/msaa-plan.md P-D8, Mesa's
 * st_atom_msaa.c): the lowest floor(value x samples) samples, the others
 * under `invert`; bit n is sample n (docs/hw/3d.md "Multisampling") */
u32  gl_ms_coverage_mask(u32 samples, GLfloat value, GLboolean invert);
/* the drawable rectangle [x0,x1) x [y0,y1) (top-down rows) of GL window
 * box (x, y, w, h), clipped to the drawable */
void gl_box_to_rows(const struct gl_drawable *dr, GLint x, GLint y, GLint w, GLint h,
                    u32 *x0, u32 *y0, u32 *x1, u32 *y1);

/* ------------------------------------------------------------ tex.c */

int  gl_tex_open(void);             /* the TIC/TSC bookkeeping (gl_drv_open) */
void gl_tex_close(void);            /* every buffer freed (the channel is idle or lost) */
void gl_tex_kicked(u32 seq);        /* after every kick: the batch's entries and frees get its fence */
void gl_tex_reap(void);             /* frees the buffers whose fence has passed */
/* the buffer goes once the GPU is done with what used it in batch `batch` */
void gl_tex_defer_free(struct gl_bo *bo, u32 batch);
/* a context's texture state: its namespace (or NULL: a new one), its
 * default texture; 0, or non-zero (no memory) */
int  gl_tex_context_init(struct gl_context *c, struct gl_texns *ns);
void gl_tex_context_fini(struct gl_context *c);
/* the units' TIC/TSC entries before a draw; GL_D_PROG in c->dirty when
 * what a unit samples changes (unit_on, unit_base: a depth texture's is
 * its GL_DEPTH_TEXTURE_MODE's, unit_shadow). 0: nothing can be drawn
 * (lost) */
int  gl_tex_validate(struct gl_context *c);
/* GL 1.4 3.8.14, before gl_validate (gl_ffmap_needs): may unit u compare,
 * i.e. does the texture its enables name have a depth base level and
 * GL_TEXTURE_COMPARE_MODE GL_COMPARE_R_TO_TEXTURE (its completeness aside):
 * its r then reaches the program */
int  gl_tex_unit_compares(const struct gl_context *c, u32 u);
/* the units' TIC entries are read by the batch being written (again: a kick
 * between gl_tex_validate and the draw starts a new batch) */
void gl_tex_touch(struct gl_context *c);
int  gl_tex_complete(struct gl_texobj *t);
/* the hardware side of a storage format (g3d_tex) */
const struct g3d_tex_fmt *gl_tex_fmt(u32 th);
/* GL_TEXTURE_ENV_MODE x base format -> the texture stage (GL 1.1 table
 * 3.11; ffmap.c) */
void gl_tex_env_stage(GLenum mode, u32 base, struct ff_tss *t);
/* a unit in GL_COMBINE or GL_COMBINE4_NV mode -> the texture stage: the
 * functions, sources and operands as stage operations and arguments, the
 * scales as the 2X/4X operations or the stage's shifts (unit: the unit's
 * own number, for a GL_TEXTUREn_ARB source) */
void gl_tex_combine_stage(GLenum mode, const struct gl_combine *cb, u32 unit, struct ff_tss *t);

/* ------------------------------------------------------------ pal.c */

/* GL_EXT_paletted_texture and GL_EXT_shared_texture_palette
 * (docs/history/plans/paletted.md 3.3): the tables, the index images' conversion */
extern const struct gl_pal gl_pal_init;     /* every table's initial one: one RGBA entry (1, 1, 1, 1) */
/* the table t's index levels read: the shared one while its enable is on, else t's own */
const struct gl_pal *gl_pal_of(const struct gl_context *c, const struct gl_texobj *t);
/* entry i by table 6.1 (glGetColorTableEXT, glGetTexImage) */
void gl_pal_get_rgba(const struct gl_pal *p, u32 i, u8 *rgba);
/* gl_tex_validate, for a unit that samples t's index levels: converted
 * again when the table in force is not the one they were; 0, or 1 (no
 * ring space) */
int  gl_pal_validate(struct gl_context *c, struct gl_texobj *t);
/* an object's table and every level's indices freed (tex.c obj_unref) */
void gl_pal_obj_free(struct gl_texobj *t);
void gl_pal_context_fini(struct gl_context *c);    /* the proxies' and the shared table (context.c) */

/* ------------------------------------------------------------ ffmap.c */

/* GL state -> the generators' D3D-style state block (shader/frontend/keys.h) */
void gl_ffmap_state(const struct gl_context *c, struct ff_d3d_state *s);
/* what the vertex program reads beyond the compact immediate layout, from
 * the state alone: the immediate mode takes the wide layout for it */
#define GL_NEED_NORMAL   0x01u
#define GL_NEED_SCOLOR   0x02u              /* GL 1.4's secondary colour: GL_COLOR_SUM without lighting (3.9) */
#define GL_NEED_FOG      0x04u              /* GL 1.4's fog coordinate: fog from GL_FOG_COORDINATE (3.10) */
#define GL_NEED_UNITS4   0x08u              /* a unit beyond the first two may sample: the wide4 layout (WP9) */
#define GL_NEED_TC4(u)   (0x10u << (u))     /* unit u's r and q: generation, its texture matrix, a cube map, a
                                             * 3D texture, a depth compare (GL 1.4 3.8.14: r is the reference) */
u32  gl_ffmap_needs(const struct gl_context *c);
/* the immediate layout a draw takes (GL_LAYOUT_*) by what its program
 * reads (gl_ffmap_needs) and the units whose q may not be 1 (qmask: units
 * 0 and 1 need the wide layout for it; units 2 and 3 sample only from the
 * wide4 one, which has their q) */
static __inline u32 gl_layout_of(u32 need, u32 qmask)
{
    if (need & GL_NEED_UNITS4) return GL_LAYOUT_WIDE4;
    return need || (qmask & 3u) ? GL_LAYOUT_WIDE : GL_LAYOUT_COMPACT;
}
/* the draw's units whose coordinates may have a q other than 1 (imm.c,
 * arrays.c), before gl_validate: the keys project them */
void gl_ffmap_src(struct gl_context *c, u32 qmask);
/* GL 1.4's points (3.3): is the distance attenuation other than (1, 0, 0);
 * GL_POINT_SIZE_MIN and _MAX clamped to GL_POINT_SIZE_RANGE; the size
 * clamped to those (the derived size of an unattenuated point, POINT_SIZE);
 * and, before gl_validate, the draw's primitive: one that makes points
 * (GL_POINTS, a polygon mode GL_POINT) under the attenuation takes the
 * program's size (imm.c, arrays.c, draw.c) */
int  gl_point_atten(const struct gl_context *c);
void gl_point_range(const struct gl_context *c, GLfloat *lo, GLfloat *hi);
GLfloat gl_point_derived(const struct gl_context *c);
void gl_ffmap_prim(struct gl_context *c, GLenum prim);
/* ... and the program keys of a draw: the state block's keys with GL's
 * fog distance (keys.h ff_fog_distance) */
void gl_ffmap_keys(const struct gl_context *c, struct ffvs_key *vk, struct ffps_key *pk);
/* the fixed-function vertex program's constants (shader/frontend/ffconst.h),
 * k[0 .. nvec) */
void gl_ffmap_vs_constants(const struct gl_context *c, GLfloat (*k)[4], u32 nvec);
void gl_ffmap_ps_constants(const struct gl_context *c, GLfloat (*k)[4], u32 nvec);

/* ------------------------------------------------------------ matrix.c */

/* r = the inverse of m; 0, or non-zero (singular: r is m's adjugate scaled
 * by 0, i.e. zero) */
int  gl_mat_invert(struct gl_mat *r, const struct gl_mat *m);

/* ------------------------------------------------------------ light.c */

/* table 6.9-6.11's initial lighting state */
void gl_light_state_init(struct gl_state *s);
/* GL_COLOR_MATERIAL: the tracked components of the material take the
 * current colour (2.13.3); while it is on, at its glEnable and glDisable,
 * a glColorMaterial change and glGetMaterial */
void gl_light_track(struct gl_context *c);

/* ------------------------------------------------------------ texgen.c */

/* table 6.14's initial coordinate generation */
void gl_texgen_state_init(struct gl_state *s);
/* the texture matrix of unit u is not the identity; its last row is not
 * (0, 0, 0, 1) (it makes a q) */
int  gl_texmat_on(const struct gl_context *c, u32 u);
int  gl_texmat_projective(const struct gl_context *c, u32 u);

#endif /* NV50_GL_INT_H */
