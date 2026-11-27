/* SPDX-License-Identifier: MIT */
/*
 * gettab.h - every glGet and glIsEnabled name of GL 1.1's state tables
 * (the GL 1.1 specification, 6.2, tables 6.5-6.21: the state whose get
 * command is glGetBooleanv, glGetIntegerv, glGetFloatv, glGetDoublev or
 * glIsEnabled), with its count, how the integer and boolean queries
 * convert it (6.1.2), its initial value and the file that answers it
 * (docs/history/plans/gl11-plan.md WP9). Walked by gl/tests/test_gl_get.c (a new
 * context: every value exact) and by the scene basic/get-all
 * (scenes_get.c: through the GL API, also on Mesa and in the guest).
 *
 * The names of the other get commands (glGetLight, glGetMaterial,
 * glGetTexEnv, glGetTexGen, glGetTexParameter, glGetTexLevelParameter,
 * glGetClipPlane, glGetMap, glGetPixelMap, glGetPolygonStipple,
 * glGetPointerv, glGetString) are not here: those commands have their
 * own tests. Extension names are not GL 1.1's.
 *
 * Each row has the version that names it (11, 12, 13, 14; docs/history/plans/gl13-plan.md
 * 3.7): the walks judge the rows up to the version in force and count a
 * later row's name as one no answer may come for. The rows of GL 1.2 and
 * 1.3 follow GL 1.1's under their own GT_ROWVER (WP5, WP6), GL 1.4's under
 * 14 with the extension row that also brings each (GT_ROWEXT;
 * docs/history/plans/gl14-plan.md 3.7): such a row is judged while the version or
 * the row is in force.
 *
 * Plain data: no GL calls, no C runtime (gltest links none).
 */
#ifndef NV50_GL_GETTAB_H
#define NV50_GL_GETTAB_H

#include "glapi.h"

/* how a value converts (6.1.2) */
enum {
    GT_B,       /* a boolean: 0 or 1 in every form */
    GT_I,       /* an integer: exact in every form */
    GT_F,       /* a float: glGetIntegerv rounds it to the nearest integer */
    GT_C,       /* a colour component, a depth range or clear value, a normal coordinate: glGetIntegerv maps
                 * [-1, 1] linearly onto [-2^31, 2^31 - 1] (table 2.6) */
    GT_M,       /* a mask (unsigned): exact; an implementation may answer all ones as -1 or as 2^32 - 1 in float */
    GT_E,       /* an enum: exact */
    GT_X        /* a matrix: 16 floats, rounded by glGetIntegerv; initially the identity */
};

/* who answers it (gl/get.c's query and the getter chain, gl_int.h) */
enum {
    GO_GET,     /* get.c's own switch, arrays.c's gl_array_query, gl_cap_index */
    GO_CAPS,    /* caps.c's limits (rule 1: reported after their scenes pass) */
    GO_INDEX,   /* index.c (WP9, E1) */
    GO_ACCUM,   /* accum.c (WP9, E2) */
    GO_LIST,    /* list.c (WP1) */
    GO_ATTRIB,  /* attrib.c (WP2) */
    GO_PIXEL,   /* pixel.c (WP3) */
    GO_RPOS,    /* rpos.c (WP3) */
    GO_RASTER,  /* state.c's gl_raster_get (WP5) */
    GO_TEXIMAGE,/* teximage.c (WP4) */
    GO_EVAL,    /* eval.c (WP6) */
    GO_SELECT,  /* select.c (WP7) */
    GO_COUNT
};

/* The owners whose getter is not merged yet: their names may be
 * unanswered (GL_INVALID_ENUM), which the walks count and print as handed
 * over, not as a failure; an answer is judged like any other. None since
 * every package is merged: every name is judged. */
#define GT_OPEN_OWNERS 0u

/* flags */
#define GT_CAP   0x01u  /* a glIsEnabled name too (then n 1, GT_B) */
#define GT_MIN   0x02u  /* implementation-dependent: each value at least v[i] (GL 1.1's minimum) */
#define GT_RANGE 0x04u  /* a range: v[0] at most v[0] given, v[1] at least v[1] given */
#define GT_GRAN  0x08u  /* a granularity: above 0 */
#define GT_DRAW  0x10u  /* depends on the drawable or the pixel format (viewport, scissor box, bits, buffers):
                         * the walks judge it themselves */
#define GT_VAR   0x20u  /* state the scenes change and GL gives no way to put back (the raster position, the
                         * arrays' pointers, the selection buffer), or that scenes.c's reset sets to another
                         * value (projection, dither): basic/get-all judges its conversions, not its value */
#define GT_LIMIT 0x40u  /* caps.c's pending_limits[]: not answered until its scene passes (GL_OPT_EXT_TEST
                         * answers it); the walks print an unanswered one */
#define GT_ONES  0x80u  /* a mask initially all ones (v[] unused) */

struct gt_row {
    GLenum pname;
    const char *name;
    unsigned char n, type, owner, flags;
    unsigned char ver;      /* the version that names it: 11, 12, 13, 14 */
    const char *ext;        /* an extension row that brings the name before its version (GL_EXTENSIONS's
                             * name; gl_caps_has_ext), or NULL */
    double v[4];
};

/* the rows take the version GT_ROWVER and the extension row GT_ROWEXT stand
 * for where they are written (GT_ROWEXT: NULL but in GL 1.4's rows below) */
#define GT_ROWVER 11
#define GT_ROWEXT NULL
#define GT_ONE(p, t, o, f, a)            { p, #p, 1, t, o, f, GT_ROWVER, GT_ROWEXT, { a, 0, 0, 0 } }
#define GT_TWO(p, t, o, f, a, b)         { p, #p, 2, t, o, f, GT_ROWVER, GT_ROWEXT, { a, b, 0, 0 } }
#define GT_THREE(p, t, o, f, a, b, c)    { p, #p, 3, t, o, f, GT_ROWVER, GT_ROWEXT, { a, b, c, 0 } }
#define GT_FOUR(p, t, o, f, a, b, c, d)  { p, #p, 4, t, o, f, GT_ROWVER, GT_ROWEXT, { a, b, c, d } }
#define GT_ENABLE(p, o, on)              { p, #p, 1, GT_B, o, GT_CAP, GT_ROWVER, GT_ROWEXT, { on, 0, 0, 0 } }
#define GT_MATRIX(p, f)                  { p, #p, 16, GT_X, GO_GET, f, GT_ROWVER, GT_ROWEXT, { 0, 0, 0, 0 } }

static const struct gt_row gt_rows[] = {
    /* table 6.5: current values and associated data */
    GT_FOUR(GL_CURRENT_COLOR, GT_C, GO_GET, 0, 1, 1, 1, 1),
    GT_ONE(GL_CURRENT_INDEX, GT_F, GO_INDEX, 0, 1),
    GT_FOUR(GL_CURRENT_TEXTURE_COORDS, GT_F, GO_GET, 0, 0, 0, 0, 1),
    GT_THREE(GL_CURRENT_NORMAL, GT_C, GO_GET, 0, 0, 0, 1),
    GT_FOUR(GL_CURRENT_RASTER_POSITION, GT_F, GO_RPOS, GT_VAR, 0, 0, 0, 1),
    GT_ONE(GL_CURRENT_RASTER_DISTANCE, GT_F, GO_RPOS, GT_VAR, 0),
    GT_FOUR(GL_CURRENT_RASTER_COLOR, GT_C, GO_RPOS, GT_VAR, 1, 1, 1, 1),
    GT_ONE(GL_CURRENT_RASTER_INDEX, GT_F, GO_RPOS, GT_VAR, 1),
    GT_FOUR(GL_CURRENT_RASTER_TEXTURE_COORDS, GT_F, GO_RPOS, GT_VAR, 0, 0, 0, 1),
    GT_ONE(GL_CURRENT_RASTER_POSITION_VALID, GT_B, GO_RPOS, GT_VAR, 1),
    GT_ONE(GL_EDGE_FLAG, GT_B, GO_RASTER, 0, 1),
    /* table 6.6: vertex arrays */
    GT_ENABLE(GL_VERTEX_ARRAY, GO_GET, 0),
    GT_ONE(GL_VERTEX_ARRAY_SIZE, GT_I, GO_GET, GT_VAR, 4),
    GT_ONE(GL_VERTEX_ARRAY_TYPE, GT_E, GO_GET, GT_VAR, GL_FLOAT),
    GT_ONE(GL_VERTEX_ARRAY_STRIDE, GT_I, GO_GET, GT_VAR, 0),
    GT_ENABLE(GL_NORMAL_ARRAY, GO_GET, 0),
    GT_ONE(GL_NORMAL_ARRAY_TYPE, GT_E, GO_GET, GT_VAR, GL_FLOAT),
    GT_ONE(GL_NORMAL_ARRAY_STRIDE, GT_I, GO_GET, GT_VAR, 0),
    GT_ENABLE(GL_COLOR_ARRAY, GO_GET, 0),
    GT_ONE(GL_COLOR_ARRAY_SIZE, GT_I, GO_GET, GT_VAR, 4),
    GT_ONE(GL_COLOR_ARRAY_TYPE, GT_E, GO_GET, GT_VAR, GL_FLOAT),
    GT_ONE(GL_COLOR_ARRAY_STRIDE, GT_I, GO_GET, GT_VAR, 0),
    GT_ENABLE(GL_INDEX_ARRAY, GO_GET, 0),
    GT_ONE(GL_INDEX_ARRAY_TYPE, GT_E, GO_GET, GT_VAR, GL_FLOAT),
    GT_ONE(GL_INDEX_ARRAY_STRIDE, GT_I, GO_GET, GT_VAR, 0),
    GT_ENABLE(GL_TEXTURE_COORD_ARRAY, GO_GET, 0),
    GT_ONE(GL_TEXTURE_COORD_ARRAY_SIZE, GT_I, GO_GET, GT_VAR, 4),
    GT_ONE(GL_TEXTURE_COORD_ARRAY_TYPE, GT_E, GO_GET, GT_VAR, GL_FLOAT),
    GT_ONE(GL_TEXTURE_COORD_ARRAY_STRIDE, GT_I, GO_GET, GT_VAR, 0),
    GT_ENABLE(GL_EDGE_FLAG_ARRAY, GO_GET, 0),
    GT_ONE(GL_EDGE_FLAG_ARRAY_STRIDE, GT_I, GO_GET, GT_VAR, 0),
    /* table 6.7: transformation */
    GT_MATRIX(GL_MODELVIEW_MATRIX, 0),
    GT_MATRIX(GL_PROJECTION_MATRIX, GT_VAR),
    GT_MATRIX(GL_TEXTURE_MATRIX, 0),
    GT_FOUR(GL_VIEWPORT, GT_I, GO_GET, GT_DRAW, 0, 0, 0, 0),
    GT_TWO(GL_DEPTH_RANGE, GT_C, GO_GET, 0, 0, 1),
    GT_ONE(GL_MODELVIEW_STACK_DEPTH, GT_I, GO_GET, 0, 1),
    GT_ONE(GL_PROJECTION_STACK_DEPTH, GT_I, GO_GET, 0, 1),
    GT_ONE(GL_TEXTURE_STACK_DEPTH, GT_I, GO_GET, 0, 1),
    GT_ONE(GL_MATRIX_MODE, GT_E, GO_GET, 0, GL_MODELVIEW),
    GT_ENABLE(GL_NORMALIZE, GO_GET, 0),
    GT_ENABLE(GL_CLIP_PLANE0, GO_GET, 0),
    GT_ENABLE(GL_CLIP_PLANE1, GO_GET, 0),
    GT_ENABLE(GL_CLIP_PLANE2, GO_GET, 0),
    GT_ENABLE(GL_CLIP_PLANE3, GO_GET, 0),
    GT_ENABLE(GL_CLIP_PLANE4, GO_GET, 0),
    GT_ENABLE(GL_CLIP_PLANE5, GO_GET, 0),
    /* table 6.8: colouring */
    GT_FOUR(GL_FOG_COLOR, GT_C, GO_GET, 0, 0, 0, 0, 0),
    GT_ONE(GL_FOG_INDEX, GT_F, GO_GET, 0, 0),
    GT_ONE(GL_FOG_DENSITY, GT_F, GO_GET, 0, 1),
    GT_ONE(GL_FOG_START, GT_F, GO_GET, 0, 0),
    GT_ONE(GL_FOG_END, GT_F, GO_GET, 0, 1),
    GT_ONE(GL_FOG_MODE, GT_E, GO_GET, 0, GL_EXP),
    GT_ENABLE(GL_FOG, GO_GET, 0),
    GT_ONE(GL_SHADE_MODEL, GT_E, GO_GET, 0, GL_SMOOTH),
    /* tables 6.9, 6.10: lighting (the lights' and materials' own values are glGetLight's, glGetMaterial's) */
    GT_ENABLE(GL_LIGHTING, GO_GET, 0),
    GT_ENABLE(GL_COLOR_MATERIAL, GO_GET, 0),
    GT_ONE(GL_COLOR_MATERIAL_PARAMETER, GT_E, GO_GET, 0, GL_AMBIENT_AND_DIFFUSE),
    GT_ONE(GL_COLOR_MATERIAL_FACE, GT_E, GO_GET, 0, GL_FRONT_AND_BACK),
    GT_FOUR(GL_LIGHT_MODEL_AMBIENT, GT_C, GO_GET, 0, 0.2, 0.2, 0.2, 1),
    GT_ONE(GL_LIGHT_MODEL_LOCAL_VIEWER, GT_B, GO_GET, 0, 0),
    GT_ONE(GL_LIGHT_MODEL_TWO_SIDE, GT_B, GO_GET, 0, 0),
    GT_ENABLE(GL_LIGHT0, GO_GET, 0),
    GT_ENABLE(GL_LIGHT1, GO_GET, 0),
    GT_ENABLE(GL_LIGHT2, GO_GET, 0),
    GT_ENABLE(GL_LIGHT3, GO_GET, 0),
    GT_ENABLE(GL_LIGHT4, GO_GET, 0),
    GT_ENABLE(GL_LIGHT5, GO_GET, 0),
    GT_ENABLE(GL_LIGHT6, GO_GET, 0),
    GT_ENABLE(GL_LIGHT7, GO_GET, 0),
    /* table 6.11: rasterisation */
    GT_ONE(GL_POINT_SIZE, GT_F, GO_GET, 0, 1),
    GT_ENABLE(GL_POINT_SMOOTH, GO_GET, 0),
    GT_ONE(GL_LINE_WIDTH, GT_F, GO_GET, 0, 1),
    GT_ENABLE(GL_LINE_SMOOTH, GO_GET, 0),
    GT_ONE(GL_LINE_STIPPLE_PATTERN, GT_I, GO_RASTER, 0, 65535),
    GT_ONE(GL_LINE_STIPPLE_REPEAT, GT_I, GO_RASTER, 0, 1),
    GT_ENABLE(GL_LINE_STIPPLE, GO_GET, 0),
    GT_ENABLE(GL_CULL_FACE, GO_GET, 0),
    GT_ONE(GL_CULL_FACE_MODE, GT_E, GO_GET, 0, GL_BACK),
    GT_ONE(GL_FRONT_FACE, GT_E, GO_GET, 0, GL_CCW),
    GT_ENABLE(GL_POLYGON_SMOOTH, GO_GET, 0),
    GT_TWO(GL_POLYGON_MODE, GT_E, GO_GET, 0, GL_FILL, GL_FILL),
    GT_ONE(GL_POLYGON_OFFSET_FACTOR, GT_F, GO_GET, 0, 0),
    GT_ONE(GL_POLYGON_OFFSET_UNITS, GT_F, GO_GET, 0, 0),
    GT_ENABLE(GL_POLYGON_OFFSET_POINT, GO_GET, 0),
    GT_ENABLE(GL_POLYGON_OFFSET_LINE, GO_GET, 0),
    GT_ENABLE(GL_POLYGON_OFFSET_FILL, GO_GET, 0),
    GT_ENABLE(GL_POLYGON_STIPPLE, GO_GET, 0),
    /* table 6.12: texturing (the objects' and environments' values are glGetTex*'s) */
    GT_ENABLE(GL_TEXTURE_1D, GO_GET, 0),
    GT_ENABLE(GL_TEXTURE_2D, GO_GET, 0),
    GT_ONE(GL_TEXTURE_BINDING_1D, GT_I, GO_TEXIMAGE, 0, 0),
    GT_ONE(GL_TEXTURE_BINDING_2D, GT_I, GO_GET, 0, 0),
    GT_ENABLE(GL_TEXTURE_GEN_S, GO_GET, 0),
    GT_ENABLE(GL_TEXTURE_GEN_T, GO_GET, 0),
    GT_ENABLE(GL_TEXTURE_GEN_R, GO_GET, 0),
    GT_ENABLE(GL_TEXTURE_GEN_Q, GO_GET, 0),
    /* table 6.14: pixel operations */
    GT_ENABLE(GL_SCISSOR_TEST, GO_GET, 0),
    GT_FOUR(GL_SCISSOR_BOX, GT_I, GO_GET, GT_DRAW, 0, 0, 0, 0),
    GT_ENABLE(GL_ALPHA_TEST, GO_GET, 0),
    GT_ONE(GL_ALPHA_TEST_FUNC, GT_E, GO_GET, 0, GL_ALWAYS),
    GT_ONE(GL_ALPHA_TEST_REF, GT_C, GO_GET, 0, 0),
    GT_ENABLE(GL_STENCIL_TEST, GO_GET, 0),
    GT_ONE(GL_STENCIL_FUNC, GT_E, GO_GET, 0, GL_ALWAYS),
    GT_ONE(GL_STENCIL_VALUE_MASK, GT_M, GO_GET, GT_ONES, 0),
    GT_ONE(GL_STENCIL_REF, GT_I, GO_GET, 0, 0),
    GT_ONE(GL_STENCIL_FAIL, GT_E, GO_GET, 0, GL_KEEP),
    GT_ONE(GL_STENCIL_PASS_DEPTH_FAIL, GT_E, GO_GET, 0, GL_KEEP),
    GT_ONE(GL_STENCIL_PASS_DEPTH_PASS, GT_E, GO_GET, 0, GL_KEEP),
    GT_ENABLE(GL_DEPTH_TEST, GO_GET, 0),
    GT_ONE(GL_DEPTH_FUNC, GT_E, GO_GET, 0, GL_LESS),
    GT_ENABLE(GL_BLEND, GO_GET, 0),
    GT_ONE(GL_BLEND_SRC, GT_E, GO_GET, 0, GL_ONE),
    GT_ONE(GL_BLEND_DST, GT_E, GO_GET, 0, GL_ZERO),
    { GL_DITHER, "GL_DITHER", 1, GT_B, GO_GET, GT_CAP | GT_VAR, GT_ROWVER, GT_ROWEXT, { 1, 0, 0, 0 } },
    GT_ENABLE(GL_INDEX_LOGIC_OP, GO_GET, 0),    /* also GL_LOGIC_OP, the same value */
    GT_ENABLE(GL_COLOR_LOGIC_OP, GO_GET, 0),
    GT_ONE(GL_LOGIC_OP_MODE, GT_E, GO_RASTER, 0, GL_COPY),
    /* table 6.15: framebuffer control */
    GT_ONE(GL_DRAW_BUFFER, GT_E, GO_GET, GT_DRAW, GL_BACK),
    GT_ONE(GL_INDEX_WRITEMASK, GT_M, GO_INDEX, GT_ONES, 0),
    GT_FOUR(GL_COLOR_WRITEMASK, GT_B, GO_GET, 0, 1, 1, 1, 1),
    GT_ONE(GL_DEPTH_WRITEMASK, GT_B, GO_GET, 0, 1),
    GT_ONE(GL_STENCIL_WRITEMASK, GT_M, GO_GET, GT_ONES, 0),
    GT_FOUR(GL_COLOR_CLEAR_VALUE, GT_C, GO_GET, 0, 0, 0, 0, 0),
    GT_ONE(GL_INDEX_CLEAR_VALUE, GT_F, GO_INDEX, 0, 0),
    GT_ONE(GL_DEPTH_CLEAR_VALUE, GT_C, GO_GET, 0, 1),
    GT_ONE(GL_STENCIL_CLEAR_VALUE, GT_I, GO_GET, 0, 0),
    GT_FOUR(GL_ACCUM_CLEAR_VALUE, GT_C, GO_ACCUM, 0, 0, 0, 0, 0),
    /* table 6.16: pixels (the maps' entries are glGetPixelMap's) */
    GT_ONE(GL_UNPACK_SWAP_BYTES, GT_B, GO_GET, 0, 0),
    GT_ONE(GL_UNPACK_LSB_FIRST, GT_B, GO_GET, 0, 0),
    GT_ONE(GL_UNPACK_ROW_LENGTH, GT_I, GO_GET, 0, 0),
    GT_ONE(GL_UNPACK_SKIP_ROWS, GT_I, GO_GET, 0, 0),
    GT_ONE(GL_UNPACK_SKIP_PIXELS, GT_I, GO_GET, 0, 0),
    GT_ONE(GL_UNPACK_ALIGNMENT, GT_I, GO_GET, 0, 4),
    GT_ONE(GL_PACK_SWAP_BYTES, GT_B, GO_GET, 0, 0),
    GT_ONE(GL_PACK_LSB_FIRST, GT_B, GO_GET, 0, 0),
    GT_ONE(GL_PACK_ROW_LENGTH, GT_I, GO_GET, 0, 0),
    GT_ONE(GL_PACK_SKIP_ROWS, GT_I, GO_GET, 0, 0),
    GT_ONE(GL_PACK_SKIP_PIXELS, GT_I, GO_GET, 0, 0),
    GT_ONE(GL_PACK_ALIGNMENT, GT_I, GO_GET, 0, 4),
    GT_ONE(GL_MAP_COLOR, GT_B, GO_PIXEL, 0, 0),
    GT_ONE(GL_MAP_STENCIL, GT_B, GO_PIXEL, 0, 0),
    GT_ONE(GL_INDEX_SHIFT, GT_I, GO_PIXEL, 0, 0),
    GT_ONE(GL_INDEX_OFFSET, GT_I, GO_PIXEL, 0, 0),
    GT_ONE(GL_RED_SCALE, GT_F, GO_PIXEL, 0, 1),
    GT_ONE(GL_GREEN_SCALE, GT_F, GO_PIXEL, 0, 1),
    GT_ONE(GL_BLUE_SCALE, GT_F, GO_PIXEL, 0, 1),
    GT_ONE(GL_ALPHA_SCALE, GT_F, GO_PIXEL, 0, 1),
    GT_ONE(GL_DEPTH_SCALE, GT_F, GO_PIXEL, 0, 1),
    GT_ONE(GL_RED_BIAS, GT_F, GO_PIXEL, 0, 0),
    GT_ONE(GL_GREEN_BIAS, GT_F, GO_PIXEL, 0, 0),
    GT_ONE(GL_BLUE_BIAS, GT_F, GO_PIXEL, 0, 0),
    GT_ONE(GL_ALPHA_BIAS, GT_F, GO_PIXEL, 0, 0),
    GT_ONE(GL_DEPTH_BIAS, GT_F, GO_PIXEL, 0, 0),
    GT_ONE(GL_ZOOM_X, GT_F, GO_PIXEL, 0, 1),
    GT_ONE(GL_ZOOM_Y, GT_F, GO_PIXEL, 0, 1),
    GT_ONE(GL_PIXEL_MAP_I_TO_I_SIZE, GT_I, GO_PIXEL, 0, 1),
    GT_ONE(GL_PIXEL_MAP_S_TO_S_SIZE, GT_I, GO_PIXEL, 0, 1),
    GT_ONE(GL_PIXEL_MAP_I_TO_R_SIZE, GT_I, GO_PIXEL, 0, 1),
    GT_ONE(GL_PIXEL_MAP_I_TO_G_SIZE, GT_I, GO_PIXEL, 0, 1),
    GT_ONE(GL_PIXEL_MAP_I_TO_B_SIZE, GT_I, GO_PIXEL, 0, 1),
    GT_ONE(GL_PIXEL_MAP_I_TO_A_SIZE, GT_I, GO_PIXEL, 0, 1),
    GT_ONE(GL_PIXEL_MAP_R_TO_R_SIZE, GT_I, GO_PIXEL, 0, 1),
    GT_ONE(GL_PIXEL_MAP_G_TO_G_SIZE, GT_I, GO_PIXEL, 0, 1),
    GT_ONE(GL_PIXEL_MAP_B_TO_B_SIZE, GT_I, GO_PIXEL, 0, 1),
    GT_ONE(GL_PIXEL_MAP_A_TO_A_SIZE, GT_I, GO_PIXEL, 0, 1),
    GT_ONE(GL_READ_BUFFER, GT_E, GO_GET, GT_DRAW, GL_BACK),
    /* table 6.17: evaluators (the maps themselves are glGetMap's) */
    GT_ENABLE(GL_MAP1_VERTEX_3, GO_GET, 0),
    GT_ENABLE(GL_MAP1_VERTEX_4, GO_GET, 0),
    GT_ENABLE(GL_MAP1_INDEX, GO_GET, 0),
    GT_ENABLE(GL_MAP1_COLOR_4, GO_GET, 0),
    GT_ENABLE(GL_MAP1_NORMAL, GO_GET, 0),
    GT_ENABLE(GL_MAP1_TEXTURE_COORD_1, GO_GET, 0),
    GT_ENABLE(GL_MAP1_TEXTURE_COORD_2, GO_GET, 0),
    GT_ENABLE(GL_MAP1_TEXTURE_COORD_3, GO_GET, 0),
    GT_ENABLE(GL_MAP1_TEXTURE_COORD_4, GO_GET, 0),
    GT_ENABLE(GL_MAP2_VERTEX_3, GO_GET, 0),
    GT_ENABLE(GL_MAP2_VERTEX_4, GO_GET, 0),
    GT_ENABLE(GL_MAP2_INDEX, GO_GET, 0),
    GT_ENABLE(GL_MAP2_COLOR_4, GO_GET, 0),
    GT_ENABLE(GL_MAP2_NORMAL, GO_GET, 0),
    GT_ENABLE(GL_MAP2_TEXTURE_COORD_1, GO_GET, 0),
    GT_ENABLE(GL_MAP2_TEXTURE_COORD_2, GO_GET, 0),
    GT_ENABLE(GL_MAP2_TEXTURE_COORD_3, GO_GET, 0),
    GT_ENABLE(GL_MAP2_TEXTURE_COORD_4, GO_GET, 0),
    GT_TWO(GL_MAP1_GRID_DOMAIN, GT_F, GO_EVAL, 0, 0, 1),
    GT_FOUR(GL_MAP2_GRID_DOMAIN, GT_F, GO_EVAL, 0, 0, 1, 0, 1),
    GT_ONE(GL_MAP1_GRID_SEGMENTS, GT_I, GO_EVAL, 0, 1),
    GT_TWO(GL_MAP2_GRID_SEGMENTS, GT_I, GO_EVAL, 0, 1, 1),
    GT_ENABLE(GL_AUTO_NORMAL, GO_GET, 0),
    /* table 6.18: hints */
    GT_ONE(GL_PERSPECTIVE_CORRECTION_HINT, GT_E, GO_GET, 0, GL_DONT_CARE),
    GT_ONE(GL_POINT_SMOOTH_HINT, GT_E, GO_GET, 0, GL_DONT_CARE),
    GT_ONE(GL_LINE_SMOOTH_HINT, GT_E, GO_GET, 0, GL_DONT_CARE),
    GT_ONE(GL_POLYGON_SMOOTH_HINT, GT_E, GO_GET, 0, GL_DONT_CARE),
    GT_ONE(GL_FOG_HINT, GT_E, GO_GET, 0, GL_DONT_CARE),
    /* table 6.19: implementation-dependent values (v: GL 1.1's minimum) */
    GT_ONE(GL_MAX_LIGHTS, GT_I, GO_CAPS, GT_MIN, 8),
    GT_ONE(GL_MAX_CLIP_PLANES, GT_I, GO_CAPS, GT_MIN, 6),
    GT_ONE(GL_MAX_MODELVIEW_STACK_DEPTH, GT_I, GO_CAPS, GT_MIN, 32),
    GT_ONE(GL_MAX_PROJECTION_STACK_DEPTH, GT_I, GO_CAPS, GT_MIN, 2),
    GT_ONE(GL_MAX_TEXTURE_STACK_DEPTH, GT_I, GO_CAPS, GT_MIN, 2),
    GT_ONE(GL_SUBPIXEL_BITS, GT_I, GO_CAPS, GT_MIN, 4),
    GT_ONE(GL_MAX_TEXTURE_SIZE, GT_I, GO_CAPS, GT_MIN, 64),
    GT_ONE(GL_MAX_PIXEL_MAP_TABLE, GT_I, GO_CAPS, GT_MIN | GT_LIMIT, 32),
    GT_ONE(GL_MAX_NAME_STACK_DEPTH, GT_I, GO_CAPS, GT_MIN | GT_LIMIT, 64),
    GT_ONE(GL_MAX_LIST_NESTING, GT_I, GO_CAPS, GT_MIN | GT_LIMIT, 64),
    GT_ONE(GL_MAX_EVAL_ORDER, GT_I, GO_CAPS, GT_MIN | GT_LIMIT, 8),
    GT_TWO(GL_MAX_VIEWPORT_DIMS, GT_I, GO_CAPS, GT_MIN, 128, 128),     /* "as large as the visible screen": the
                                                                         * scenes' largest drawable here */
    GT_ONE(GL_MAX_ATTRIB_STACK_DEPTH, GT_I, GO_CAPS, GT_MIN | GT_LIMIT, 16),
    GT_ONE(GL_MAX_CLIENT_ATTRIB_STACK_DEPTH, GT_I, GO_CAPS, GT_MIN | GT_LIMIT, 16),
    GT_ONE(GL_AUX_BUFFERS, GT_I, GO_GET, GT_MIN, 0),
    GT_ONE(GL_RGBA_MODE, GT_B, GO_GET, 0, 1),
    GT_ONE(GL_INDEX_MODE, GT_B, GO_INDEX, 0, 0),
    GT_ONE(GL_DOUBLEBUFFER, GT_B, GO_GET, GT_DRAW, 1),
    GT_ONE(GL_STEREO, GT_B, GO_GET, 0, 0),
    GT_TWO(GL_POINT_SIZE_RANGE, GT_F, GO_CAPS, GT_RANGE, 1, 1),
    GT_ONE(GL_POINT_SIZE_GRANULARITY, GT_F, GO_CAPS, GT_GRAN, 0),
    GT_TWO(GL_LINE_WIDTH_RANGE, GT_F, GO_CAPS, GT_RANGE, 1, 1),
    GT_ONE(GL_LINE_WIDTH_GRANULARITY, GT_F, GO_CAPS, GT_GRAN, 0),
    /* table 6.20: the pixel format's depths */
    GT_ONE(GL_RED_BITS, GT_I, GO_GET, GT_DRAW, 0),
    GT_ONE(GL_GREEN_BITS, GT_I, GO_GET, GT_DRAW, 0),
    GT_ONE(GL_BLUE_BITS, GT_I, GO_GET, GT_DRAW, 0),
    GT_ONE(GL_ALPHA_BITS, GT_I, GO_GET, GT_DRAW, 0),
    GT_ONE(GL_INDEX_BITS, GT_I, GO_INDEX, 0, 0),
    GT_ONE(GL_DEPTH_BITS, GT_I, GO_GET, GT_DRAW, 0),
    GT_ONE(GL_STENCIL_BITS, GT_I, GO_GET, GT_DRAW, 0),
    GT_ONE(GL_ACCUM_RED_BITS, GT_I, GO_ACCUM, GT_DRAW, 0),
    GT_ONE(GL_ACCUM_GREEN_BITS, GT_I, GO_ACCUM, GT_DRAW, 0),
    GT_ONE(GL_ACCUM_BLUE_BITS, GT_I, GO_ACCUM, GT_DRAW, 0),
    GT_ONE(GL_ACCUM_ALPHA_BITS, GT_I, GO_ACCUM, GT_DRAW, 0),
    /* table 6.21: miscellaneous (the error is glGetError's) */
    GT_ONE(GL_LIST_BASE, GT_I, GO_LIST, 0, 0),
    GT_ONE(GL_LIST_INDEX, GT_I, GO_LIST, 0, 0),
    GT_ONE(GL_LIST_MODE, GT_E, GO_LIST, 0, 0),
    GT_ONE(GL_ATTRIB_STACK_DEPTH, GT_I, GO_ATTRIB, 0, 0),
    GT_ONE(GL_CLIENT_ATTRIB_STACK_DEPTH, GT_I, GO_ATTRIB, 0, 0),
    GT_ONE(GL_NAME_STACK_DEPTH, GT_I, GO_SELECT, 0, 0),
    GT_ONE(GL_RENDER_MODE, GT_E, GO_SELECT, 0, GL_RENDER),
    GT_ONE(GL_SELECTION_BUFFER_SIZE, GT_I, GO_SELECT, GT_VAR, 0),
    GT_ONE(GL_FEEDBACK_BUFFER_SIZE, GT_I, GO_SELECT, GT_VAR, 0),
    GT_ONE(GL_FEEDBACK_BUFFER_TYPE, GT_E, GO_SELECT, GT_VAR, GL_2D),
    /* GL 1.2's names: every glGet and glIsEnabled name of 1.2.1's tables
     * 6.5-6.27 that GL 1.1's lack (WP5's audit), then 1.3's (WP8) under 13.
     * Not rows: the imaging subset's (gray in those tables, 3.6.2: the
     * colour matrix and its stacks, colour tables, convolution, histogram,
     * minmax, the post-convolution and post-colour-matrix scales and
     * biases, GL_BLEND_COLOR, GL_BLEND_EQUATION), which are not offered
     * (docs/history/plans/gl13-plan.md X1): the walks' scan finds no answer for
     * them; and the texture objects' and images' new values
     * (GL_TEXTURE_WRAP_R, _MIN_LOD, _MAX_LOD, _BASE_LEVEL, _MAX_LEVEL,
     * GL_TEXTURE_DEPTH), which are glGetTexParameter's and
     * glGetTexLevelParameter's */
#undef GT_ROWVER
#define GT_ROWVER 12
    /* 1.2.1 table 6.17: the pixel store's three-dimensional images (WP1) */
    GT_ONE(GL_UNPACK_IMAGE_HEIGHT, GT_I, GO_PIXEL, 0, 0),
    GT_ONE(GL_UNPACK_SKIP_IMAGES, GT_I, GO_PIXEL, 0, 0),
    GT_ONE(GL_PACK_IMAGE_HEIGHT, GT_I, GO_PIXEL, 0, 0),
    GT_ONE(GL_PACK_SKIP_IMAGES, GT_I, GO_PIXEL, 0, 0),
    /* 3D textures (1.2.1 6.2: the texture objects' enable and binding, the implementation-dependent limit; WP3) */
    GT_ENABLE(GL_TEXTURE_3D, GO_GET, 0),
    GT_ONE(GL_TEXTURE_BINDING_3D, GT_I, GO_TEXIMAGE, 0, 0),
    GT_ONE(GL_MAX_3D_TEXTURE_SIZE, GT_I, GO_CAPS, GT_MIN | GT_LIMIT, 16),
    /* 1.2.1 table 6.11: the light model's colour control (WP4) */
    GT_ONE(GL_LIGHT_MODEL_COLOR_CONTROL, GT_E, GO_GET, 0, GL_SINGLE_COLOR),
    /* 1.2.1 table 6.7: normal rescaling (GL_EXT_rescale_normal's number) */
    GT_ENABLE(GL_RESCALE_NORMAL, GO_GET, 0),
    /* 1.2.1 table 6.25: the aliased ranges (3.3, 3.4: at least the smooth maxima rounded) and the smooth ones,
     * whose numbers are GL 1.1's GL_POINT_SIZE_RANGE, _GRANULARITY, GL_LINE_WIDTH_RANGE, _GRANULARITY (the rows
     * above, judged again under 1.2's names); the recommended sizes of glDrawRangeElements (2.8: no minimum) */
    GT_TWO(GL_ALIASED_POINT_SIZE_RANGE, GT_F, GO_CAPS, GT_RANGE | GT_LIMIT, 1, 1),
    GT_TWO(GL_SMOOTH_POINT_SIZE_RANGE, GT_F, GO_CAPS, GT_RANGE, 1, 1),
    GT_ONE(GL_SMOOTH_POINT_SIZE_GRANULARITY, GT_F, GO_CAPS, GT_GRAN, 0),
    GT_TWO(GL_ALIASED_LINE_WIDTH_RANGE, GT_F, GO_CAPS, GT_RANGE | GT_LIMIT, 1, 1),
    GT_TWO(GL_SMOOTH_LINE_WIDTH_RANGE, GT_F, GO_CAPS, GT_RANGE, 1, 1),
    GT_ONE(GL_SMOOTH_LINE_WIDTH_GRANULARITY, GT_F, GO_CAPS, GT_GRAN, 0),
    GT_ONE(GL_MAX_ELEMENTS_INDICES, GT_I, GO_CAPS, GT_MIN | GT_LIMIT, 0),
    GT_ONE(GL_MAX_ELEMENTS_VERTICES, GT_I, GO_CAPS, GT_MIN | GT_LIMIT, 0),
    /* GL 1.3's names: every glGet and glIsEnabled name of 1.3's tables
     * 6.5-6.29 that 1.2.1's lack (WP6). Several have the numbers of
     * extensions reported before (GL_ARB_multitexture, GL_ARB_texture_cube_map):
     * answered by them at every version and judged here under 1.3's
     * names. Not rows: GL_TRANSPOSE_COLOR_MATRIX (the imaging subset's,
     * X1); the texture environment's combine state (glGetTexEnv's) and
     * the images' GL_TEXTURE_COMPRESSED and _IMAGE_SIZE
     * (glGetTexLevelParameter's) */
#undef GT_ROWVER
#define GT_ROWVER 13
    /* 1.3 table 6.6: the client's active unit (2.7) */
    GT_ONE(GL_CLIENT_ACTIVE_TEXTURE, GT_E, GO_GET, 0, GL_TEXTURE0),
    /* 1.3 table 6.8: the matrices transposed (6.1.2; the projection as GL_PROJECTION_MATRIX's row) */
    GT_MATRIX(GL_TRANSPOSE_MODELVIEW_MATRIX, 0),
    GT_MATRIX(GL_TRANSPOSE_PROJECTION_MATRIX, GT_VAR),
    GT_MATRIX(GL_TRANSPOSE_TEXTURE_MATRIX, 0),
    /* 1.3 table 6.13: multisample (3.2.1, 4.1.3; X4: kept and answered, no effect) */
    GT_ENABLE(GL_MULTISAMPLE, GO_GET, 1),
    GT_ENABLE(GL_SAMPLE_ALPHA_TO_COVERAGE, GO_GET, 0),
    GT_ENABLE(GL_SAMPLE_ALPHA_TO_ONE, GO_GET, 0),
    GT_ENABLE(GL_SAMPLE_COVERAGE, GO_GET, 0),
    GT_ONE(GL_SAMPLE_COVERAGE_VALUE, GT_F, GO_GET, 0, 1),
    GT_ONE(GL_SAMPLE_COVERAGE_INVERT, GT_B, GO_GET, 0, 0),
    /* 1.3 table 6.15: the cube map enable and binding, the active unit (3.8.13, 2.7) */
    GT_ENABLE(GL_TEXTURE_CUBE_MAP, GO_GET, 0),
    GT_ONE(GL_TEXTURE_BINDING_CUBE_MAP, GT_I, GO_GET, 0, 0),
    GT_ONE(GL_ACTIVE_TEXTURE, GT_E, GO_GET, 0, GL_TEXTURE0),
    /* 1.3 table 6.24: the compression hint (5.6) */
    GT_ONE(GL_TEXTURE_COMPRESSION_HINT, GT_E, GO_GET, 0, GL_DONT_CARE),
    /* 1.3 tables 6.26-6.27: the implementation-dependent values: the units and the cube maps' size (1.3's
     * minima 2 and 16), the compressed formats (the list's count is the number's: test_gl_get and the
     * walks judge it by the number; gl/'s are S3TC's three while their row is in force), the multisample
     * buffers of the pixel format (none: X4) */
    GT_ONE(GL_MAX_TEXTURE_UNITS, GT_I, GO_CAPS, GT_MIN, 2),
    GT_ONE(GL_MAX_CUBE_MAP_TEXTURE_SIZE, GT_I, GO_CAPS, GT_MIN, 16),
    GT_ONE(GL_NUM_COMPRESSED_TEXTURE_FORMATS, GT_I, GO_GET, GT_MIN, 0),
    { GL_COMPRESSED_TEXTURE_FORMATS, "GL_COMPRESSED_TEXTURE_FORMATS", 0, GT_E, GO_GET, 0, GT_ROWVER, GT_ROWEXT, { 0, 0, 0, 0 } },
    GT_ONE(GL_SAMPLE_BUFFERS, GT_I, GO_GET, GT_DRAW, 0),
    GT_ONE(GL_SAMPLES, GT_I, GO_GET, GT_DRAW, 0),
    /* GL 1.4's names (docs/history/plans/gl14-plan.md 3.7, WP8's audit): every
     * glGet and glIsEnabled name of 1.4's tables 6.5-6.31 that 1.3's lack
     * (23), each under the extension row that also brings it (the walks
     * judge it while the version or the row is in force). Not rows: the
     * texture objects' new values (table 6.15: GL_TEXTURE_LOD_BIAS,
     * GL_DEPTH_TEXTURE_MODE, GL_TEXTURE_COMPARE_MODE and _FUNC,
     * GL_GENERATE_MIPMAP; glGetTexParameter's), GL_TEXTURE_DEPTH_SIZE (table
     * 6.16, glGetTexLevelParameter's), the unit's GL_TEXTURE_LOD_BIAS
     * (table 6.17, glGetTexEnv's), the two arrays' pointers (glGetPointerv's),
     * the imaging subset's other names (D1). Table 6.18 lists
     * GL_BLEND_SRC_RGB and _DST_RGB "(v1.3: BLEND_SRC)", "(v1.3: BLEND_DST)":
     * numbers of their own (GL_EXT_blend_func_separate's), so 1.3's rows
     * above stay and answer the same pair */
#undef GT_ROWVER
#define GT_ROWVER 14
#undef GT_ROWEXT
#define GT_ROWEXT "GL_EXT_secondary_color"
    /* 1.4 table 6.9: the colour sum (3.9; "fog/enable": GL_FOG_BIT and GL_ENABLE_BIT; WP5) */
    GT_ENABLE(GL_COLOR_SUM, GO_GET, 0),
    /* 1.4 tables 6.5 and 6.6: the current secondary colour (2.7, alpha 1:
     * imm.c) and its array (2.8; WP5) */
    GT_FOUR(GL_CURRENT_SECONDARY_COLOR, GT_C, GO_GET, 0, 0, 0, 0, 1),
    GT_ENABLE(GL_SECONDARY_COLOR_ARRAY, GO_GET, 0),
    GT_ONE(GL_SECONDARY_COLOR_ARRAY_SIZE, GT_I, GO_GET, GT_VAR, 3),
    GT_ONE(GL_SECONDARY_COLOR_ARRAY_TYPE, GT_E, GO_GET, GT_VAR, GL_FLOAT),
    GT_ONE(GL_SECONDARY_COLOR_ARRAY_STRIDE, GT_I, GO_GET, GT_VAR, 0),
    /* 1.4 tables 6.5, 6.6 and 6.9: the current fog coordinate, its array,
     * the fog source (2.7, 2.8, 3.10; WP5) */
#undef GT_ROWEXT
#define GT_ROWEXT "GL_EXT_fog_coord"
    GT_ONE(GL_CURRENT_FOG_COORDINATE, GT_F, GO_GET, 0, 0),
    GT_ENABLE(GL_FOG_COORDINATE_ARRAY, GO_GET, 0),
    GT_ONE(GL_FOG_COORDINATE_ARRAY_TYPE, GT_E, GO_GET, GT_VAR, GL_FLOAT),
    GT_ONE(GL_FOG_COORDINATE_ARRAY_STRIDE, GT_I, GO_GET, GT_VAR, 0),
    GT_ONE(GL_FOG_COORDINATE_SOURCE, GT_E, GO_GET, 0, GL_FRAGMENT_DEPTH),
    /* 1.4 table 6.18: blending (4.1.7; WP1): the constant colour, the
     * equation (either equation row brings it), the factor pairs apart */
#undef GT_ROWEXT
#define GT_ROWEXT "GL_EXT_blend_color"
    GT_FOUR(GL_BLEND_COLOR, GT_C, GO_GET, 0, 0, 0, 0, 0),
#undef GT_ROWEXT
#define GT_ROWEXT "GL_EXT_blend_minmax|GL_EXT_blend_subtract"
    GT_ONE(GL_BLEND_EQUATION, GT_E, GO_GET, 0, GL_FUNC_ADD),
#undef GT_ROWEXT
#define GT_ROWEXT "GL_EXT_blend_func_separate"
    GT_ONE(GL_BLEND_SRC_RGB, GT_E, GO_GET, 0, GL_ONE),
    GT_ONE(GL_BLEND_DST_RGB, GT_E, GO_GET, 0, GL_ZERO),
    GT_ONE(GL_BLEND_SRC_ALPHA, GT_E, GO_GET, 0, GL_ONE),
    GT_ONE(GL_BLEND_DST_ALPHA, GT_E, GO_GET, 0, GL_ZERO),
    /* 1.4 table 6.12: the point parameters (3.3; WP4): min, max (the larger
     * range's top), the fade threshold, the attenuation */
#undef GT_ROWEXT
#define GT_ROWEXT "GL_ARB_point_parameters|GL_EXT_point_parameters"
    GT_ONE(GL_POINT_SIZE_MIN, GT_F, GO_GET, 0, 0),
    GT_ONE(GL_POINT_SIZE_MAX, GT_F, GO_GET, GT_MIN, 64),  /* the larger range's top: gl/'s 64 (point14/state) */
    GT_ONE(GL_POINT_FADE_THRESHOLD_SIZE, GT_F, GO_GET, 0, 1),
    GT_THREE(GL_POINT_DISTANCE_ATTENUATION, GT_F, GO_GET, 0, 1, 0, 0),
    /* 1.4 table 6.26: the mipmap generation hint (5.6; WP6) */
#undef GT_ROWEXT
#define GT_ROWEXT "GL_SGIS_generate_mipmap"
    GT_ONE(GL_GENERATE_MIPMAP_HINT, GT_E, GO_GET, 0, GL_DONT_CARE),
    /* 1.4 table 6.27: the bias's bound (3.8.8; 1.4's minimum 2; gl/'s 15,
     * caps.c lodbias/max), GL_EXT_texture_lod_bias's number */
#undef GT_ROWEXT
#define GT_ROWEXT "GL_EXT_texture_lod_bias"
    GT_ONE(GL_MAX_TEXTURE_LOD_BIAS, GT_F, GO_CAPS, GT_MIN, 2),
#undef GT_ROWEXT
#define GT_ROWEXT NULL
};
#define GT_ROWS (sizeof gt_rows / sizeof gt_rows[0])

/* the owners' names, for the walks' lines */
static const char *const gt_owner_name[GO_COUNT] = {
    "get.c", "caps.c", "index.c (WP9)", "accum.c (WP9)", "list.c (WP1)", "attrib.c (WP2)", "pixel.c (WP3)",
    "rpos.c (WP3)", "state.c gl_raster_get (WP5)", "teximage.c (WP4)", "eval.c (WP6)", "select.c (WP7)",
};

#endif
