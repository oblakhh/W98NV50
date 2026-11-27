/* SPDX-License-Identifier: MIT */
/*
 * gl_ref.c - the conformance scenes of gl/tests/scenes.c on the host's own
 * OpenGL, Mesa's software rasteriser (llvmpipe), as a check of the
 * scenes' models that needs neither the card nor the guest
 * (docs/testing.md 2.7; phase 8 step G8).
 *
 *   build/gl-ref [group|group/name ...]   the scenes (none: all) on an
 *                                         offscreen 64x48 and a 67x53
 *                                         RGBA8 pbuffer with depth 24 and
 *                                         stencil 8, then on a 64x48
 *                                         framebuffer object of 4 and one
 *                                         of 8 samples (below)
 *
 * The multisample objects (docs/history/plans/msaa-plan.md 3.7): llvmpipe has EGL
 * pbuffer configurations with 4 and 8 samples, but glReadPixels from such a
 * pbuffer fails ("no readbuffer"), so the scenes draw into a framebuffer
 * object of 4 or 8 samples (glRenderbufferStorageMultisample: RGBA8 and
 * DEPTH24_STENCIL8) bound in place of the pbuffer, with gls.ms the samples,
 * gls.app_ms 1 and gls.pos the positions glGetMultisamplefv answers. Every
 * group runs there with the per-sample models, a check of those models
 * against a second implementation. gl-ref's own glReadPixels, glCopyPixels
 * and glCopyTex* resolve the object into a single-sampled one by
 * glBlitFramebuffer (the scissor test off) and read from that; depth and
 * stencil come through the blit as one sample (Mesa's choice), not as the
 * mean and the centremost sample gl/ reads, which are known differences.
 * glDrawBuffer and glReadBuffer take the default framebuffer's names
 * (GL_FRONT, GL_BACK, ...) as its colour attachment, and the queries,
 * glPushAttrib and glPopAttrib answer and keep the names the scenes set.
 * While a display list is compiled the wrappers do nothing of their own
 * (their state changes would be compiled): the real command, on the
 * multisampled object.
 *
 * A scene that fails here and passes on the card (gl-gpu) has a model
 * that follows the card rather than GL, or GL leaves the case open; one
 * that fails on the card and passes here points at gl/. Mesa takes
 * GL_CLAMP to GL's letter (the border colour blended in), so the scenes
 * run with clamp_spec as gl-gpu's GlClampSpec configuration does. Some
 * checks are about gl/ itself, not GL (known[] below: the limits and
 * strings gl/ reports, its texture storage and completeness rule, the
 * card's filter weights): their failures here are printed "known" and not
 * counted; every G8 scene must pass, every G10 one but fog/across on
 * a Mesa older than ref/mesa's, and every G21 one (light, material,
 * texgen, texmat, cube) but cube/incomplete-2d, where Mesa reads the
 * target order differently (known[]). The multisample objects have their
 * own few (known_ms[]: depth through the blit, glDrawPixels under a zoom).
 *
 * No GL or EGL header is needed: libEGL.so.1 is opened at run time
 * (EGL_PLATFORM_SURFACELESS_MESA, a pbuffer, the compatibility profile)
 * and every GL entry comes from eglGetProcAddress. LIBGL_ALWAYS_SOFTWARE
 * is set before EGL loads, so the host's GPU is never used and nothing
 * touches the card. Without libEGL or a usable configuration the program
 * says so and exits 0 ("gl-ref: skipped"). Output: "gl-ref: ok   ...",
 * "gl-ref: FAIL ...", "gl-ref: info ...", the last line "gl-ref: done: N
 * failure(s) of M checks (K known differences of Mesa)" (docs/testing.md 3.1).
 */
#include "scenes.h"
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef void *EGLDisplay;
typedef void *EGLConfig;
typedef void *EGLContext;
typedef void *EGLSurface;
typedef int EGLint;
typedef unsigned int EGLBoolean;
typedef unsigned int EGLenum;

#define EGL_PLATFORM_SURFACELESS_MESA 0x31DD
#define EGL_SURFACE_TYPE    0x3033
#define EGL_PBUFFER_BIT     0x0001
#define EGL_RED_SIZE        0x3024
#define EGL_GREEN_SIZE      0x3023
#define EGL_BLUE_SIZE       0x3022
#define EGL_ALPHA_SIZE      0x3021
#define EGL_DEPTH_SIZE      0x3025
#define EGL_STENCIL_SIZE    0x3026
#define EGL_RENDERABLE_TYPE 0x3040
#define EGL_OPENGL_BIT      0x0008
#define EGL_NONE            0x3038
#define EGL_WIDTH           0x3057
#define EGL_HEIGHT          0x3056
#define EGL_OPENGL_API      0x30A2

/* GL 3.0's framebuffer objects and GL 3.2's sample positions (Mesa's
 * GL/glext.h) */
#define GL_READ_FRAMEBUFFER         0x8CA8
#define GL_DRAW_FRAMEBUFFER         0x8CA9
#define GL_FRAMEBUFFER              0x8D40
#define GL_RENDERBUFFER             0x8D41
#define GL_FRAMEBUFFER_COMPLETE     0x8CD5
#define GL_COLOR_ATTACHMENT0        0x8CE0
#define GL_DEPTH_STENCIL_ATTACHMENT 0x821A
#define GL_DEPTH24_STENCIL8         0x88F0
#define GL_SAMPLE_POSITION          0x8E50

typedef void (*fnptr)(void);
static fnptr (*egl_proc)(const char *);
static unsigned fails, checks;

/* a function from dlsym (ISO C has no cast between data and function pointers) */
static fnptr fn_of(void *p)
{
    fnptr f;
    memcpy(&f, &p, sizeof f);
    return f;
}

/* checks that are about gl/ or the card rather than GL, and why Mesa
 * answers otherwise (2026-11-15, Mesa 26.0 llvmpipe, GL 4.5 compatibility) */
static const struct { const char *scene, *why; } known[] = {
    { "basic/points ", "Mesa's points go to 256 (gl/ reports 1..1 until G16)" },
    { "basic/lines ", "Mesa's lines go to 255 (gl/ reports 1..1)" },
    { "basic/errors ", "the version and extension strings are gl/'s" },
    { "xform/stacks ", "Mesa's projection and texture stacks are deeper than GL 1.1's 2" },
    { "xform/viewport-max ", "Mesa's viewports go to 16384" },
    { "tex/formats ", "Mesa stores RGBA4, RGB5_A1 and RGB5 at their resolution (gl/: 8 bits)" },
    { "tex/mipmap ", "llvmpipe's level of detail and weights are not the G92's (the model's 1/256)" },
    { "tex/names ", "GL 2.0 and later take sizes that are not powers of two" },
    { "tex/incomplete ", "Mesa wants the same internal format on every level (gl/: the same storage)" },
    { "compat/unit-numbers ", "Mesa takes any glMultiTexCoordARB target's low 3 bits and has 8 units (gl/: the unit numbers below "
                              "GL_MAX_TEXTURE_UNITS only)" },
    /* G10, 2026-11-16, Mesa 26.0.8 */
    { "basic/fresh ", "GL leaves a new drawable's contents undefined; gl/ clears them to colour 0, depth 1, stencil 0 "
                      "(gl/fb.c)" },
    { "fog/across ", "Mesa 26.0 takes |z_eye| per vertex and interpolates it; the absolute value per fragment, as gl/ "
                     "takes it, is in ref/mesa's 27.0-devel (ffvertex_prog.c build_fog, st_nir_lower_fog, issue 15407)" },
    /* G21, 2026-11-16, Mesa 26.0.8 */
    { "cube/incomplete-2d ", "Mesa takes the next enabled target with a complete texture (texstate.c "
                             "update_ff_texture_state: the 2D texture); gl/ takes the cube map, the first enabled one "
                             "(3.8.15), and an incomplete one leaves the unit off" },
    /* the GL 1.1 completion's pixel scenes (WP3), 2026-11-21, Mesa 26.0.8 */
    { "texborder/e4 ", "Mesa strips a texture border (width without the border, border 0, offset -1 refused); gl/ keeps the border in the sizes (E4)" },
    { "pixstore/swap ", "Mesa reads swapped elements from the wrong place under a row length and skips" },
    { "bitmap/fog ", "Mesa does not fog a bitmap's fragments at the raster distance (3.7, 3.10)" },
    { "drawpix/index-transfer ", "Mesa's glDrawPixels leaves out the index shift and offset, and reads a GL_BITMAP "
                                 "image's rows elsewhere than glBitmap's" },
    { "zsrect/transfer ", "Mesa's glDrawPixels of stencil indices leaves out the shift, the offset and GL_MAP_STENCIL" },
    /* gl11 WP6, 2026-11-21, Mesa 26.0.8 */
    { "eval/getmap-order ", "Mesa returns a 2D map's control points with the v index fastest (eval.c "
                            "_mesa_copy_map_points2f); glGetMap's reference page: the u index fastest" },
    { "eval/normals GL_AUTO_NORMAL, v reversed", "Mesa 26.0 takes the automatic normal by the normalised "
                                                 "parameters, so a reversed domain does not turn it over (5.1: by u "
                                                 "and v); ref/mesa's 27.0-devel scales it by du dv (vbo_exec_eval.c)" },
    /* GL 1.1 completion WP2, 2026-11-21, Mesa 26.0.8 */
    { "attrib/enable GL_LIGHT0 .. GL_LIGHT7 back ", "Mesa's pop_enable_group saves the light enables and does not "
                                                   "restore them (attrib.c; GL 1.1 table 6.10: lighting/enable)" },
    { "attrib/color-buffer drawn after a pop over glDrawBuffer(GL_NONE) ",
      "gl-ref's pbuffer (GL_DRAW_BUFFER GL_BACK, GL_READ_BUFFER GL_FRONT): after glDrawBuffer(GL_NONE) and back to "
      "GL_BACK, by the calls as by the pop alike, Mesa's draws reach no buffer that glReadPixels of either reads" },
    /* docs/history/plans/gl11-plan.md WP5, 2026-11-20, Mesa 26.0.8 */
    { "wide/lines GL_LINE_WIDTH_RANGE", "Mesa's lines go to 255 in tenths (gl/: 1..10 in eighths, the card's)" },
    { "wide/points GL_POINT_SIZE_RANGE", "Mesa's points go to 256 in tenths (gl/: 1..64 in sixteenths, the card's)" },
    { "edgeflag/arrays GL_TRIANGLE_STRIP", "Mesa takes the current edge flag for a strip's vertices; GL 1.1 2.6.2 "
                                           "flags only separate triangles, quadrilaterals and polygons" },
    { "wide/smooth-points a point", "llvmpipe draws GL_POINT_SMOOTH points aliased (no pixel in part; their coverage "
                                    "sums within 5 %)" },
    { "wide/smooth-polygons ", "llvmpipe draws GL_POLYGON_SMOOTH polygons aliased" },
    { "stipple/line-polymode ", "llvmpipe's stipple counter in polygon mode GL_LINE follows none of the three "
                                "readings; the card starts it at each polygon and runs it on around the edges "
                                "(Mesa's tnl RESET_STIPPLE), as the scene judges" },
    /* docs/history/plans/gl11-plan.md WP5b, 2026-11-21, Mesa 26.0.8 */
    { "xform/vertex-w glVertex4 with w lit", "Mesa's lights take the eye coordinates undivided by their w "
                                             "(ffvertex_prog.c build_lighting: VPpli = Ppli - V); GL 1.1 2.13.1's "
                                             "vectors are between points, x / w: gl/ divides (ffvs.c eye_point)" },
    /* docs/history/plans/gl11-plan.md WP7, 2026-11-21, Mesa 26.0.8 */
    { "select/polymode ", "Mesa selects what the polygon mode would draw (a polygon around the volume drawn as points "
                          "or lines: no hit); GL 1.1 5.2: the polygon itself, regardless of glPolygonMode" },
    { "feedback/reset ", "Mesa 26.0 writes GL_LINE_TOKEN for every segment of lines, strips and loops "
                         "(GL_LINE_RESET_TOKEN only for a polygon's first edge under GL_LINE); GL 1.1 5.3: "
                         "GL_LINE_RESET_TOKEN where the stipple starts again (3.4.2)" },
    { "feedback/flat ", "Mesa on llvmpipe returns every vertex's own colour under GL_FLAT (the flat shading is the "
                        "fragment program's); GL 1.1 2.13.7: the provoking vertex's colour for the primitive" },
    { "feedback/flat-lines ", "as feedback/flat: Mesa returns each end's own colour under GL_FLAT" },
    { "feedback/edgeflag ", "Mesa 26.0 writes nothing in feedback for a primitive drawn with an edge flag (glEdgeFlag, "
                            "the edge flag array) under GL_LINE and GL_POINT, and leaves out the edge the clipping "
                            "adds along the volume's side (GL 1.1 2.11: a boundary edge)" },
    /* docs/history/plans/gl13-plan.md WP1, 2026-11-22, Mesa 26.0.8 */
    { "packed/drawpix fields of 5 and 6 bits", "Mesa's glDrawPixels widens a packed field of 5 or 6 bits to 8 by "
                                              "replicating its bits (one step off at some values); 1.2.1 3.6.4: "
                                              "c / (2^N - 1), then the framebuffer's rounding (2.13.9)" },
    { "packed/getteximage 10-bit fields", "Mesa's glGetTexImage widens an 8-bit texel to a 10-bit field by "
                                          "replicating its bits (u_format's unorm conversion); table 4.7: "
                                          "(2^10 - 1) c to the nearest" },
    /* docs/history/plans/gl13-plan.md WP3, 2026-11-22, Mesa 26.0.8 */
    { "tex3d/border ", "Mesa strips a texture border (sizes without it, border 0, offset -1 refused); gl/ keeps the "
                       "border in the sizes (X2, as E4)" },
    { "tex3d/texlevel level 1 with a border", "Mesa strips a texture border (as tex3d/border)" },
    { "tex3d/texlevel an undefined level's internal format", "Mesa answers GL_RGBA (GL 3.0's initial value); 1.2.1 "
                                                             "table 6.12: 1" },
    { "tex3d/incomplete ", "Mesa takes the next enabled target with a complete texture (as cube/incomplete-2d); gl/ "
                           "takes the 3D texture, the first enabled one (3.8.15), and an incomplete one leaves the unit "
                           "off" },
    { "tex3d/errors depth 3", "GL 2.0 and later take sizes that are not powers of two" },
    /* docs/history/plans/gl13-plan.md WP4, 2026-11-22, Mesa 26.0.8 */
    { "spec/fog fog after the colour sum: the highlight", "Mesa's colour sum is not clamped before fog "
                                                          "(ff_fragment_shader.c: an fadd, then st_nir_lower_fog); "
                                                          "1.2.1 3.9 clamps the sum to [0, 1], then 3.10 fogs it" },
    /* docs/history/plans/gl13-plan.md WP6, 2026-11-22, Mesa 26.0.8 */
    { "core13/names glActiveTexture of no unit", "Mesa's glActiveTexture takes units up to its combined image units "
                                                 "(texstate.c _mesa_max_tex_unit, later versions' rule), beyond "
                                                 "GL_TEXTURE0 + 31; 1.3 2.7: below GL_MAX_TEXTURE_UNITS" },
    { "basic/get-all GL_SAMPLE_COVERAGE_INVERT", "Mesa takes GL_SAMPLE_COVERAGE_INVERT as an enable too (enable.c: "
                                                 "glEnable and glIsEnabled of it); 1.3 4.1.3 and table 6.13: set by "
                                                 "glSampleCoverage, queried by glGetBooleanv only" },
    { "basic/get-all every name of the version in force", "as basic/get-all GL_SAMPLE_COVERAGE_INVERT (the one name "
                                                          "Mesa answers otherwise)" },
    { "core13/names the selectors after an error", "as core13/names glActiveTexture of no unit: Mesa took the unit" },
    { "core13/cube-proxy GL_PROXY_TEXTURE_CUBE_MAP while a list is compiled",
      "Mesa compiles glTexImage2D of GL_PROXY_TEXTURE_CUBE_MAP (dlist.c save_TexImage2D executes only "
      "GL_PROXY_TEXTURE_2D); 1.3 5.4 names both as executed immediately" },
    /* docs/history/plans/gl13-plan.md WP8, 2026-11-22, Mesa 26.0.8 */
    { "tex13/border-cube s and t to the border", "llvmpipe clamps a cube map's s and t to the edge whatever their "
                                                  "wrap (lp_bld_sample_soa.c: 'Technically GL allows any wrap mode'); "
                                                  "1.3 3.8.6 takes the face's s and t through 3.8.7's wraps, the "
                                                  "card's BORDER per face does" },
    { "tex13/border-cube s to the border, t to the edge", "as tex13/border-cube s and t to the border" },
    /* docs/history/plans/s3tc-plan.md WP2, 2026-11-23, Mesa 26.0.8 */
    { "s3tc/errors glCompressedTexImage3D of DXT5", "Mesa takes S3TC in 3D textures where its ES 3 compatibility is "
                                                    "on (teximage.c _mesa_target_can_be_compressed); "
                                                    "GL_EXT_texture_compression_s3tc's Errors: GL_INVALID_ENUM" },
    /* docs/history/plans/s3tc-plan.md WP3, 2026-11-23, Mesa 26.0.8 */
    { "s3tc/encode-sub glTexSubImage2D 3x5 at (0, 0)", "Mesa applies the block rule at (0, 0) too (teximage.c "
                                                       "error_check_subtexture_dimensions); the extension's amendment "
                                                       "of 3.8.2: a size short of the edge is an error only when an "
                                                       "offset is not 0" },
    { "s3tc/generic the generic formats ", "Mesa stores GL_COMPRESSED_LUMINANCE and _LUMINANCE_ALPHA compressed as "
                                           "LATC (st_format.c), which 3.8.1 allows; gl/ has no compressed format of "
                                           "those base formats and stores them uncompressed (the plan's D2)" },
    { "s3tc/s3-names GL_RGB", "Mesa answers GL_TEXTURE_INTERNAL_FORMAT of a compressed level with the EXT format it "
                              "stores (texparam.c _mesa_compressed_format_to_glenum); gl/ the S3 name given (6.1.3, "
                              "the plan's D3)" },
    { "s3tc/replaced glTexImage1D", "Mesa refuses S3TC in 1D textures (GL_INVALID_ENUM, teximage.c "
                                    "_mesa_target_can_be_compressed); 3.8.1 replaces the format by its base format" },
    { "s3tc/replaced glCopyTexImage1D", "as s3tc/replaced glTexImage1D" },
    { "s3tc/replaced glTexImage2D(DXT5) with a border", "Mesa refuses a compressed format with a border "
                                                        "(GL_INVALID_OPERATION); 3.8.1 replaces the format by its "
                                                        "base format (\"... 3D textures or borders\")" },
    { "s3tc/replaced glTexImage3D", "Mesa takes S3TC in 3D textures where its ES 3 compatibility is on and "
                                    "compresses them; 3.8.1 lets a GL that cannot replace the format by its base "
                                    "format, as gl/ does (the plan's D7)" },
    /* docs/history/plans/msaa-plan.md WP2, 2026-11-23, Mesa 26.0.8 */
    { "msaa/smooth point ", "llvmpipe draws GL_POINT_SMOOTH points aliased where it smooths at all (as "
                            "wide/smooth-points)" },
    { "msaa/smooth polygon ", "llvmpipe draws GL_POLYGON_SMOOTH polygons aliased (as wide/smooth-polygons)" },
    /* docs/history/plans/gl14-plan.md WP1, 2026-11-25, Mesa 26.0.8 */
    { "blend14/errors glBlendFunc: GL_SRC_ALPHA_SATURATE as a destination", "Mesa takes GL_SRC_ALPHA_SATURATE as a "
      "destination factor (GL 3.3 and later); 1.4's table 4.1 has it for the source only" },
    { "blend14/errors glBlendFuncSeparate: GL_SRC_ALPHA_SATURATE as the alpha destination", "as glBlendFunc's: "
      "Mesa takes it as a destination factor" },
    { "mdraw/zero-counts a first count of 0", "llvmpipe draws nothing of a glMultiDrawArrays or "
      "glMultiDrawElements whose first range has a count of 0; 1.4 2.8 draws every range whose count is above 0" },
    /* docs/history/plans/gl14-plan.md WP2, 2026-11-25, Mesa 26.0.8 */
    { "tex14/crossbar a unit that is off as the source", "1.4 3.8.13 leaves a disabled unit as a source undefined; "
      "Mesa reads (0, 0, 0, 0) (ff_fragment_shader.c load_texture), gl/ (0, 0, 0, 1) (the plan's D14)" },
    /* docs/history/plans/gl14-plan.md WP9, 2026-11-27, Mesa 26.0.8 */
    { "tex4/units glActiveTexture(GL_TEXTURE0 + GL_MAX_TEXTURE_UNITS)", "as core13/names glActiveTexture of no unit: "
      "Mesa's glActiveTexture takes units up to its combined image units (texstate.c _mesa_max_tex_unit), beyond its "
      "8 coordinate units; 1.4 2.7: below GL_MAX_TEXTURE_UNITS" },
    { "tex4/units GL_ACTIVE_TEXTURE", "as tex4/units glActiveTexture(GL_TEXTURE0 + GL_MAX_TEXTURE_UNITS): Mesa took "
      "the unit" },
    /* docs/history/plans/gl14-plan.md WP4, 2026-11-26, Mesa 26.0.8 */
    { "point14/atten off the axis", "Mesa attenuates by |z_eye| (ffvertex_prog.c build_atten_pointsize); 1.4 3.3: "
      "the eye-coordinate distance from the eye to the vertex, which gl/ takes (ffvs.c gen_point)" },
    { "point14/atten w 2", "Mesa takes the eye z undivided by w (as point14/atten off the axis); gl/ the distance of "
      "the eye point x / w, as its other point computations (gl_pos_w)" },
    { "point14/clamp size 100", "Mesa's points go to 256 (gl/: 1..64, the card's; as wide/points)" },
    { "point14/clamp size 3, min 80", "Mesa's points go to 256 (as point14/clamp size 100)" },
    { "point14/smooth a smooth point", "llvmpipe draws GL_POINT_SMOOTH points aliased (as wide/smooth-points)" },
    { "point14/errors glPointParameterf(GL_POINT_DISTANCE_ATTENUATION)", "Mesa takes the scalar form as (param, 0, "
      "0) (points.c _mesa_PointParameterf); 1.4 3.3 gives the coefficients through params, the v forms" },
    /* docs/history/plans/gl14-plan.md WP5, 2026-11-27, Mesa 26.0.8 */
    { "scolor/attrib GL_ENABLE_BIT: GL_COLOR_SUM back", "Mesa's pop_enable_group does not restore GL_COLOR_SUM "
      "(attrib.c); 1.4 table 6.9: fog/enable" },
    { "scolor/attrib GL_FOG_BIT: GL_COLOR_SUM back", "Mesa's pop of GL_FOG_BIT restores the fog enable and "
      "parameters only, not GL_COLOR_SUM (attrib.c); 1.4 table 6.9: fog/enable" },
    { "fogcoord/attrib GL_FOG_BIT: the source back", "Mesa's pop of GL_FOG_BIT does not restore "
      "GL_FOG_COORDINATE_SOURCE (attrib.c); 1.4 table 6.8: fog" },
    { "scolor/interleaved ", "Mesa's glInterleavedArrays leaves the secondary colour array on (varray.c: \"XXX also "
      "disable secondary color\"); 1.4 2.8's command sequence disables it" },
    { "scolor/bitmap a bitmap's colour sum", "Mesa's glBitmap draws its fragments without a secondary colour "
      "(st_cb_bitmap.c); 1.4 3.7: the raster position's data, its secondary colour among them (2.12)" },
    { "scolor/rasterpos the raster secondary colour", "Mesa's glBitmap draws its fragments without the raster "
      "secondary colour (as scolor/bitmap)" },
    { "scolor/fog-order fog after the colour sum: the sum clamped first", "Mesa's colour sum is not clamped before fog "
      "(as spec/fog fog after the colour sum: the highlight)" },
    { "fogcoord/bitmap ", "Mesa does not fog a bitmap's fragments at the raster distance (as bitmap/fog); 1.4 3.7 "
      "and 3.6.4: the fog coordinate is the raster distance" },
    { "genmip/3d glTex", "Mesa's 3D mipmap reduction lies up to 11/8 of a step off the 2 x 2 x 2 box mean (a "
      "level's texels as llvmpipe filters them, rounded per stage); gl/ rounds the mean, within half a step" },
    { "genmip/attrib GL_TEXTURE_BIT", "Mesa's glPopAttrib(GL_TEXTURE_BIT) leaves the bound object's GL_GENERATE_MIPMAP "
      "as it was set after the push (a texture bound and not drawn with); 1.4 table 6.16: texture" },
    { "genmip/attrib GL_HINT_BIT", "Mesa's pop of GL_HINT_BIT does not restore GL_GENERATE_MIPMAP_HINT (attrib.c "
      "lists the other hints); 1.4 table 6.29: hint" },
    /* docs/history/plans/gl14-plan.md WP7, 2026-11-27, Mesa 26.0.8 */
    { "depthtex/copy the texels' bits", "llvmpipe keeps depth textures and its depth buffer in 16 or 24 bits: a texel "
      "and glReadPixels' float of the same depth differ in their last bits, so the compare against the floats beside "
      "it goes the other way; gl/ keeps both as 32-bit floats (the plan's D7) and copies the bits" },
    { "depthtex/copy GL_DEPTH_COMPONENT16 from", "as depthtex/copy the texels' bits: llvmpipe's integer depths" },
    { "depthtex/copy GL_DEPTH_COMPONENT24 from", "as depthtex/copy the texels' bits: llvmpipe's integer depths" },
    { "depthtex/copy GL_DEPTH_COMPONENT32 from", "as depthtex/copy the texels' bits: llvmpipe's integer depths" },
    { "depthtex/copysub the texels' bits", "as depthtex/copy the texels' bits: llvmpipe's integer depths" },
    { "shadow/compare the exact boundary", "llvmpipe stores the floats of a depth image in 24 bits: the compare at "
      "the float beside a texel's depth goes the other way (as depthtex/copy the texels' bits)" },
    { "shadow/fsaa the copy's texels", "as depthtex/copy the texels' bits: llvmpipe's integer depths" },
    { "shadow/fsaa the texels at", "as depthtex/copy the texels' bits: llvmpipe's integer depths" },
    { "depthtex/1d a 1D depth texture as intensity", "Mesa samples a 1D depth texture that glCopyTexImage1D "
      "specified under GL_INTENSITY with alpha 1 (its glTexImage1D one with alpha It); 1.4 3.8.5 and table 3.22: the "
      "intensity in all four" },
    { "depthtex/proxy GL_PROXY_TEXTURE_CUBE_MAP of GL_DEPTH_COMPONENT", "Mesa takes depth cube maps (GL 3.0); 1.4 "
      "3.8.1: GL_DEPTH_COMPONENT on the 1D and 2D targets and their proxies only, GL_INVALID_OPERATION otherwise" },
    { "depthtex/errors glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X, GL_DEPTH_COMPONENT)", "as depthtex/proxy: Mesa "
      "takes depth cube maps (GL 3.0)" },
    { "depthtex/errors glCopyTexImage2D(GL_TEXTURE_CUBE_MAP_NEGATIVE_Z", "as depthtex/proxy: Mesa takes depth cube "
      "maps (GL 3.0)" },
    /* docs/history/plans/gl14-plan.md D9 after the WP7 review, 2026-11-27, Mesa 26.0.8 */
    { "depthtex/getteximage glGetTexImage(GL_DEPTH_COMPONENT, GL_FLOAT) bits", "as depthtex/copy the texels' bits: "
      "llvmpipe's integer depth textures give back the floats rounded to their bits" },
    { "depthtex/getteximage glGetTexImage of a copy", "as depthtex/copy the texels' bits: llvmpipe's integer depths" },
    { "depthtex/getteximage glGetTexImage under GL_DEPTH_SCALE", "Mesa's glGetTexImage applies GL_DEPTH_SCALE and "
      "GL_DEPTH_BIAS (texgetimage.c get_tex_depth through pack.c _mesa_pack_depth_span); 6.1.4: \"No pixel transfer "
      "operations are performed on this image\"" },
    { "shadow/state GL_TEXTURE_COMPARE_FUNC ", "Mesa takes all eight functions (GL_EXT_shadow_funcs, GL 1.5); 1.4's "
      "table 3.19 has GL_LEQUAL and GL_GEQUAL (the plan's D8)" },
};

/* the same in the multisample objects only (configurations named "msaa";
 * docs/history/plans/msaa-plan.md WP0, 2026-11-23, Mesa 26.0.8) */
static const struct { const char *scene, *why; } known_ms[] = {
    { "read/depth quads at 0.3 and from 0.1 to 0.9", "gl-ref's resolve blits depth as one sample, Mesa's choice "
      "(sample 0, off the pixel's centre); gl/ reads the mean of a pixel's samples, the plane's depth at its centre "
      "(the plan's P-D11; 1.3 4.3.2 recommends the centremost sample and allows any function of them)" },
    { "fsaa/depth ", "as read/depth quads at 0.3 and from 0.1 to 0.9: one sample through the blit, not the mean" },
    { "drawpix/zoom zoomed and mirrored images", "Mesa's glDrawPixels under a fractional zoom on a multisample "
      "buffer gives some pixels on an edge between two groups the neighbouring group; the scene's model takes the "
      "group whose zoomed rectangle holds the pixel's centre for every sample (gl/'s forced FSAA writes every "
      "sample so, the plan's P-D11), where 1.3 3.6.6 makes a fragment of each group for the samples inside its "
      "rectangle" },
    /* docs/history/plans/msaa-plan.md WP2, 2026-11-23, Mesa 26.0.8 */
    { "msaa/read depth: drawn by samples", "as read/depth quads at 0.3 and from 0.1 to 0.9: one sample through the "
      "blit, not the mean" },
    { "msaa/drawpix under glSampleCoverage(0.5)", "Mesa's glDrawPixels writes every sample whatever "
      "glSampleCoverage says; 1.3 4.1.3 applies to a pixel rectangle's fragments as to any other's (gl/ draws them "
      "through the pipeline, the coverage mask included)" },
    /* docs/history/plans/gl14-plan.md WP7, 2026-11-27, Mesa 26.0.8 */
    { "depthtex/list glCopyTexSubImage2D from a list", "a copy compiled into a list runs on gl-ref's multisampled "
      "object itself (its wrappers do nothing of their own inside a list), which Mesa refuses (GL_INVALID_OPERATION)" },
    { "depthtex/list a depth image compiled into a list, and a copy", "as depthtex/list glCopyTexSubImage2D from a "
      "list: the copy refused on the multisampled object" },
};
static unsigned nknown;

static void print(void *ctx, const char *line)
{
    unsigned i;
    (void)ctx;
    if (!strncmp(line, "FAIL ", 5))
        for (i = 0; i < sizeof known / sizeof known[0]; i++)
            if (!strncmp(line + 5, known[i].scene, strlen(known[i].scene))) {
                printf("gl-ref: known %s [%s]\n", line + 5, known[i].why);
                nknown++;
                return;
            }
    if (!strncmp(line, "FAIL ", 5) && strstr(line, " msaa "))
        for (i = 0; i < sizeof known_ms / sizeof known_ms[0]; i++)
            if (!strncmp(line + 5, known_ms[i].scene, strlen(known_ms[i].scene))) {
                printf("gl-ref: known %s [%s]\n", line + 5, known_ms[i].why);
                nknown++;
                return;
            }
    printf("gl-ref: %s\n", line);
}

/* ------------------------------------------------------------ the multisample objects */

typedef void (*pfn_gen)(GLsizei, GLuint *);
typedef void (*pfn_bind)(GLenum, GLuint);
typedef void (*pfn_storage_ms)(GLenum, GLsizei, GLenum, GLsizei, GLsizei);
typedef void (*pfn_attach)(GLenum, GLenum, GLenum, GLuint);
typedef GLenum (*pfn_status)(GLenum);
typedef void (*pfn_blit)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum);
typedef void (*pfn_sample_pos)(GLenum, GLuint, GLfloat *);
typedef void (*pfn_delete)(GLsizei, const GLuint *);

static struct {
    int on;                             /* the scenes draw into ms_fb */
    int w, h;
    GLuint ms_fb, rs_fb, rb[4];         /* the multisampled object, the resolved one, their renderbuffers */
    GLenum draw, read;                  /* the buffers the scenes named (GL_BACK, GL_FRONT, GL_NONE, ...) */
    struct { GLbitfield mask; GLenum draw, read; } stack[64];
    unsigned depth;
    /* the real entries */
    gl_pfn_ReadPixels ReadPixels;
    gl_pfn_CopyPixels CopyPixels;
    gl_pfn_CopyTexImage1D CopyTexImage1D;
    gl_pfn_CopyTexImage2D CopyTexImage2D;
    gl_pfn_CopyTexSubImage1D CopyTexSubImage1D;
    gl_pfn_CopyTexSubImage2D CopyTexSubImage2D;
    gl_pfn_CopyTexSubImage3D CopyTexSubImage3D;
    gl_pfn_DrawBuffer DrawBuffer;
    gl_pfn_ReadBuffer ReadBuffer;
    gl_pfn_GetIntegerv GetIntegerv;
    gl_pfn_GetFloatv GetFloatv;
    gl_pfn_GetDoublev GetDoublev;
    gl_pfn_GetBooleanv GetBooleanv;
    gl_pfn_PushAttrib PushAttrib;
    gl_pfn_PopAttrib PopAttrib;
    gl_pfn_IsEnabled IsEnabled;
    gl_pfn_Enable Enable;
    gl_pfn_Disable Disable;
    pfn_bind BindFramebuffer;
    pfn_blit BlitFramebuffer;
} M;

/* a default framebuffer's colour buffer name as the object's attachment */
static GLenum attachment(GLenum mode)
{
    switch (mode) {
    case GL_NONE: return GL_NONE;
    case GL_FRONT: case GL_BACK: case GL_LEFT: case GL_FRONT_LEFT: case GL_BACK_LEFT: case GL_FRONT_AND_BACK:
        return GL_COLOR_ATTACHMENT0;
    }
    return mode;                        /* the real command's error */
}

/* a display list is being compiled: the wrappers add nothing */
static int compiling(void)
{
    GLint idx = 0;
    M.GetIntegerv(GL_LIST_INDEX, &idx);
    return idx != 0;
}

/* the multisampled object resolved into rs_fb, which becomes the read
 * framebuffer (with the read buffer the scenes named); 0, or 1 while a list
 * is compiled (nothing done) */
static int resolve(void)
{
    GLboolean sc;
    if (compiling()) return 1;
    sc = M.IsEnabled(GL_SCISSOR_TEST);
    if (sc) M.Disable(GL_SCISSOR_TEST);         /* the blit is scissored (Mesa blit.c) */
    M.BindFramebuffer(GL_READ_FRAMEBUFFER, M.ms_fb);
    M.ReadBuffer(GL_COLOR_ATTACHMENT0);
    M.BindFramebuffer(GL_DRAW_FRAMEBUFFER, M.rs_fb);
    M.BlitFramebuffer(0, 0, M.w, M.h, 0, 0, M.w, M.h, GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT,
                      GL_NEAREST);
    M.BindFramebuffer(GL_DRAW_FRAMEBUFFER, M.ms_fb);
    M.ReadBuffer(attachment(M.read));           /* the object's own, as the scenes named it */
    if (sc) M.Enable(GL_SCISSOR_TEST);
    M.BindFramebuffer(GL_READ_FRAMEBUFFER, M.rs_fb);
    M.ReadBuffer(attachment(M.read));
    return 0;
}

static void unresolve(int r)
{
    if (!r) M.BindFramebuffer(GL_READ_FRAMEBUFFER, M.ms_fb);
}

static void GLAPIENTRY w_ReadPixels(GLint x, GLint y, GLsizei w, GLsizei h, GLenum f, GLenum t, GLvoid *p)
{
    int r = resolve();
    M.ReadPixels(x, y, w, h, f, t, p);
    unresolve(r);
}

static void GLAPIENTRY w_CopyPixels(GLint x, GLint y, GLsizei w, GLsizei h, GLenum type)
{
    int r = resolve();
    M.CopyPixels(x, y, w, h, type);
    unresolve(r);
}

static void GLAPIENTRY w_CopyTexImage1D(GLenum t, GLint l, GLenum f, GLint x, GLint y, GLsizei w, GLint b)
{
    int r = resolve();
    M.CopyTexImage1D(t, l, f, x, y, w, b);
    unresolve(r);
}

static void GLAPIENTRY w_CopyTexImage2D(GLenum t, GLint l, GLenum f, GLint x, GLint y, GLsizei w, GLsizei h, GLint b)
{
    int r = resolve();
    M.CopyTexImage2D(t, l, f, x, y, w, h, b);
    unresolve(r);
}

static void GLAPIENTRY w_CopyTexSubImage1D(GLenum t, GLint l, GLint xo, GLint x, GLint y, GLsizei w)
{
    int r = resolve();
    M.CopyTexSubImage1D(t, l, xo, x, y, w);
    unresolve(r);
}

static void GLAPIENTRY w_CopyTexSubImage2D(GLenum t, GLint l, GLint xo, GLint yo, GLint x, GLint y, GLsizei w, GLsizei h)
{
    int r = resolve();
    M.CopyTexSubImage2D(t, l, xo, yo, x, y, w, h);
    unresolve(r);
}

static void GLAPIENTRY w_CopyTexSubImage3D(GLenum t, GLint l, GLint xo, GLint yo, GLint zo, GLint x, GLint y, GLsizei w,
                                           GLsizei h)
{
    int r = resolve();
    M.CopyTexSubImage3D(t, l, xo, yo, zo, x, y, w, h);
    unresolve(r);
}

static void GLAPIENTRY w_DrawBuffer(GLenum mode)
{
    if (attachment(mode) == mode || compiling()) {
        M.DrawBuffer(mode);             /* an error, or compiled */
        return;
    }
    M.DrawBuffer(attachment(mode));
    M.draw = mode;
}

static void GLAPIENTRY w_ReadBuffer(GLenum mode)
{
    if (attachment(mode) == mode || compiling()) {
        M.ReadBuffer(mode);
        return;
    }
    M.ReadBuffer(attachment(mode));
    M.read = mode;
}

/* the draw and read buffers as the scenes named them */
static int buffer_query(GLenum pname, GLenum *v)
{
    if (pname == GL_DRAW_BUFFER) *v = M.draw;
    else if (pname == GL_READ_BUFFER) *v = M.read;
    else return 0;
    return 1;
}

static void GLAPIENTRY w_GetIntegerv(GLenum pname, GLint *p)
{
    GLenum v;
    M.GetIntegerv(pname, p);
    if (buffer_query(pname, &v)) p[0] = (GLint)v;
}

static void GLAPIENTRY w_GetFloatv(GLenum pname, GLfloat *p)
{
    GLenum v;
    M.GetFloatv(pname, p);
    if (buffer_query(pname, &v)) p[0] = (GLfloat)v;
}

static void GLAPIENTRY w_GetDoublev(GLenum pname, GLdouble *p)
{
    GLenum v;
    M.GetDoublev(pname, p);
    if (buffer_query(pname, &v)) p[0] = (GLdouble)v;
}

static void GLAPIENTRY w_GetBooleanv(GLenum pname, GLboolean *p)
{
    GLenum v;
    M.GetBooleanv(pname, p);
    if (buffer_query(pname, &v)) p[0] = v != GL_NONE;
}

static void GLAPIENTRY w_PushAttrib(GLbitfield mask)
{
    GLint d0 = 0, d1 = 0;
    M.GetIntegerv(GL_ATTRIB_STACK_DEPTH, &d0);
    M.PushAttrib(mask);
    M.GetIntegerv(GL_ATTRIB_STACK_DEPTH, &d1);
    if (d1 == d0 + 1 && M.depth < sizeof M.stack / sizeof M.stack[0]) {
        M.stack[M.depth].mask = mask;
        M.stack[M.depth].draw = M.draw;
        M.stack[M.depth].read = M.read;
        M.depth++;
    }
}

static void GLAPIENTRY w_PopAttrib(void)
{
    GLint d0 = 0, d1 = 0;
    M.GetIntegerv(GL_ATTRIB_STACK_DEPTH, &d0);
    M.PopAttrib();
    M.GetIntegerv(GL_ATTRIB_STACK_DEPTH, &d1);
    if (d1 == d0 - 1 && M.depth) {
        M.depth--;
        if (M.stack[M.depth].mask & GL_COLOR_BUFFER_BIT) M.draw = M.stack[M.depth].draw;
        if (M.stack[M.depth].mask & GL_PIXEL_MODE_BIT) M.read = M.stack[M.depth].read;
    }
}

static const struct { const char *name; gl_proc w; } wrapped[] = {
    { "glReadPixels", (gl_proc)w_ReadPixels }, { "glCopyPixels", (gl_proc)w_CopyPixels },
    { "glCopyTexImage1D", (gl_proc)w_CopyTexImage1D }, { "glCopyTexImage2D", (gl_proc)w_CopyTexImage2D },
    { "glCopyTexSubImage1D", (gl_proc)w_CopyTexSubImage1D }, { "glCopyTexSubImage2D", (gl_proc)w_CopyTexSubImage2D },
    { "glCopyTexSubImage3D", (gl_proc)w_CopyTexSubImage3D }, { "glDrawBuffer", (gl_proc)w_DrawBuffer },
    { "glReadBuffer", (gl_proc)w_ReadBuffer }, { "glGetIntegerv", (gl_proc)w_GetIntegerv },
    { "glGetFloatv", (gl_proc)w_GetFloatv }, { "glGetDoublev", (gl_proc)w_GetDoublev },
    { "glGetBooleanv", (gl_proc)w_GetBooleanv }, { "glPushAttrib", (gl_proc)w_PushAttrib },
    { "glPopAttrib", (gl_proc)w_PopAttrib },
};

/* the scenes' entries: the wrappers above while the object is bound */
static gl_proc ms_proc(void *ctx, const char *name)
{
    unsigned i;
    (void)ctx;
    if (M.on)
        for (i = 0; i < sizeof wrapped / sizeof wrapped[0]; i++)
            if (!strcmp(name, wrapped[i].name)) return wrapped[i].w;
    return (gl_proc)egl_proc(name);
}

/* the multisampled object of `samples` and its resolve, bound for the
 * scenes; the positions into e->pos. 0, or why not */
static const char *ms_open(int w, int h, int samples, struct gls *e)
{
    pfn_gen gen_fb = (pfn_gen)egl_proc("glGenFramebuffers"), gen_rb = (pfn_gen)egl_proc("glGenRenderbuffers");
    pfn_bind bind_rb = (pfn_bind)egl_proc("glBindRenderbuffer");
    pfn_storage_ms storage = (pfn_storage_ms)egl_proc("glRenderbufferStorageMultisample");
    pfn_attach attach = (pfn_attach)egl_proc("glFramebufferRenderbuffer");
    pfn_status status = (pfn_status)egl_proc("glCheckFramebufferStatus");
    pfn_sample_pos sample_pos = (pfn_sample_pos)egl_proc("glGetMultisamplefv");
    GLint sb = 0, sn = 0;
    int k, i;
    memset(&M, 0, sizeof M);
#define R(n) M.n = (gl_pfn_##n)egl_proc("gl" #n)
    R(ReadPixels); R(CopyPixels); R(CopyTexImage1D); R(CopyTexImage2D); R(CopyTexSubImage1D); R(CopyTexSubImage2D);
    R(CopyTexSubImage3D); R(DrawBuffer); R(ReadBuffer); R(GetIntegerv); R(GetFloatv); R(GetDoublev); R(GetBooleanv);
    R(PushAttrib); R(PopAttrib); R(IsEnabled); R(Enable); R(Disable);
#undef R
    M.BindFramebuffer = (pfn_bind)egl_proc("glBindFramebuffer");
    M.BlitFramebuffer = (pfn_blit)egl_proc("glBlitFramebuffer");
    if (!gen_fb || !gen_rb || !bind_rb || !storage || !attach || !status || !sample_pos || !M.BindFramebuffer ||
        !M.BlitFramebuffer || !M.CopyTexSubImage3D)
        return "no framebuffer object entries";
    M.w = w;
    M.h = h;
    gen_fb(1, &M.ms_fb);
    gen_fb(1, &M.rs_fb);
    gen_rb(4, M.rb);
    for (k = 0; k < 2; k++) {
        M.BindFramebuffer(GL_FRAMEBUFFER, k ? M.rs_fb : M.ms_fb);
        bind_rb(GL_RENDERBUFFER, M.rb[2 * k]);
        storage(GL_RENDERBUFFER, k ? 0 : samples, GL_RGBA8, w, h);
        attach(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, M.rb[2 * k]);
        bind_rb(GL_RENDERBUFFER, M.rb[2 * k + 1]);
        storage(GL_RENDERBUFFER, k ? 0 : samples, GL_DEPTH24_STENCIL8, w, h);
        attach(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, M.rb[2 * k + 1]);
        if (status(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) return "an incomplete framebuffer object";
    }
    bind_rb(GL_RENDERBUFFER, 0);
    M.BindFramebuffer(GL_FRAMEBUFFER, M.ms_fb);
    M.GetIntegerv(GL_SAMPLE_BUFFERS, &sb);
    M.GetIntegerv(GL_SAMPLES, &sn);
    if (sb != 1 || sn != samples) return "not the samples asked for";
    for (i = 0; i < samples && i < 8; i++) {
        GLfloat v[2] = { -1.0f, -1.0f };
        sample_pos(GL_SAMPLE_POSITION, (GLuint)i, v);
        if (v[0] < 0.0f || v[0] > 1.0f || v[1] < 0.0f || v[1] > 1.0f) return "no sample positions";
        e->pos[i][0] = v[0];
        e->pos[i][1] = v[1];
    }
    /* a double-buffered drawable's initial buffers (GL 1.1 4.2.1, 4.3.2) */
    M.DrawBuffer(GL_COLOR_ATTACHMENT0);
    M.ReadBuffer(GL_COLOR_ATTACHMENT0);
    M.draw = M.read = GL_BACK;
    while (((gl_pfn_GetError)egl_proc("glGetError"))() != GL_NO_ERROR) {
    }
    e->ms = samples;
    e->app_ms = 1;
    M.on = 1;
    return NULL;
}

static void ms_close(void)
{
    pfn_delete del_fb = (pfn_delete)egl_proc("glDeleteFramebuffers"), del_rb = (pfn_delete)egl_proc("glDeleteRenderbuffers");
    if (!M.on) return;
    M.BindFramebuffer(GL_FRAMEBUFFER, 0);
    if (del_fb) {
        del_fb(1, &M.ms_fb);
        del_fb(1, &M.rs_fb);
    }
    if (del_rb) del_rb(4, M.rb);
    M.on = 0;
}

struct config { int w, h, samples; const char *name; };
static const struct config configs[] = {
    { 64, 48, 0, "64x48 rgba8 d24s8 llvmpipe" },
    { 67, 53, 0, "67x53 rgba8 d24s8 llvmpipe" },
    /* the multisample objects (docs/history/plans/msaa-plan.md 3.7); llvmpipe has
     * no 2x (a request for 2 gets 4) */
    { 64, 48, 4, "64x48 rgba8 d24s8 llvmpipe msaa 4x" },
    { 64, 48, 8, "64x48 rgba8 d24s8 llvmpipe msaa 8x" },
};

int main(int argc, char **argv)
{
    EGLDisplay (*get_display)(EGLenum, void *, const EGLint *);
    EGLBoolean (*initialize)(EGLDisplay, EGLint *, EGLint *);
    EGLBoolean (*choose)(EGLDisplay, const EGLint *, EGLConfig *, EGLint, EGLint *);
    EGLBoolean (*bind_api)(EGLenum);
    EGLContext (*create_context)(EGLDisplay, EGLConfig, EGLContext, const EGLint *);
    EGLSurface (*create_pbuffer)(EGLDisplay, EGLConfig, const EGLint *);
    EGLBoolean (*make_current)(EGLDisplay, EGLSurface, EGLSurface, EGLContext);
    EGLBoolean (*destroy_surface)(EGLDisplay, EGLSurface);
    EGLBoolean (*destroy_context)(EGLDisplay, EGLContext);
    static const EGLint attrs[] = { EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8,
                                    EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_DEPTH_SIZE, 24, EGL_STENCIL_SIZE, 8,
                                    EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_NONE };
    EGLDisplay dpy;
    EGLConfig cfg = NULL;
    EGLint major, minor, n = 0;
    void *lib;
    unsigned i;
    setenv("LIBGL_ALWAYS_SOFTWARE", "1", 1);
    setenv("EGL_PLATFORM", "surfaceless", 1);
    if (!(lib = dlopen("libEGL.so.1", RTLD_NOW | RTLD_LOCAL)) || !dlsym(lib, "eglGetProcAddress")) {
        printf("gl-ref: skipped: no libEGL.so.1 (%s)\n", dlerror());
        return 0;
    }
    egl_proc = (fnptr (*)(const char *))fn_of(dlsym(lib, "eglGetProcAddress"));
    get_display = (EGLDisplay (*)(EGLenum, void *, const EGLint *))egl_proc("eglGetPlatformDisplayEXT");
    initialize = (EGLBoolean (*)(EGLDisplay, EGLint *, EGLint *))fn_of(dlsym(lib, "eglInitialize"));
    choose = (EGLBoolean (*)(EGLDisplay, const EGLint *, EGLConfig *, EGLint, EGLint *))fn_of(dlsym(lib, "eglChooseConfig"));
    bind_api = (EGLBoolean (*)(EGLenum))fn_of(dlsym(lib, "eglBindAPI"));
    create_context = (EGLContext (*)(EGLDisplay, EGLConfig, EGLContext, const EGLint *))fn_of(dlsym(lib, "eglCreateContext"));
    create_pbuffer = (EGLSurface (*)(EGLDisplay, EGLConfig, const EGLint *))fn_of(dlsym(lib, "eglCreatePbufferSurface"));
    make_current = (EGLBoolean (*)(EGLDisplay, EGLSurface, EGLSurface, EGLContext))fn_of(dlsym(lib, "eglMakeCurrent"));
    destroy_surface = (EGLBoolean (*)(EGLDisplay, EGLSurface))fn_of(dlsym(lib, "eglDestroySurface"));
    destroy_context = (EGLBoolean (*)(EGLDisplay, EGLContext))fn_of(dlsym(lib, "eglDestroyContext"));
    if (!get_display || !initialize || !choose || !bind_api || !create_context || !create_pbuffer || !make_current ||
        !destroy_surface || !destroy_context) {
        printf("gl-ref: skipped: libEGL lacks the surfaceless platform or a function\n");
        return 0;
    }
    dpy = get_display(EGL_PLATFORM_SURFACELESS_MESA, NULL, NULL);
    if (!dpy || !initialize(dpy, &major, &minor) || !choose(dpy, attrs, &cfg, 1, &n) || !cfg || !bind_api(EGL_OPENGL_API)) {
        printf("gl-ref: skipped: no surfaceless display with an RGBA8 D24S8 pbuffer configuration\n");
        return 0;
    }
    for (i = 0; i < sizeof configs / sizeof configs[0]; i++) {
        const struct config *k = &configs[i];
        EGLint pa[5];
        EGLContext ctx;
        EGLSurface surf;
        struct gls e;
        pa[0] = EGL_WIDTH;
        pa[1] = k->w;
        pa[2] = EGL_HEIGHT;
        pa[3] = k->h;
        pa[4] = EGL_NONE;
        if (!(ctx = create_context(dpy, cfg, NULL, NULL)) || !(surf = create_pbuffer(dpy, cfg, pa)) ||
            !make_current(dpy, surf, surf, ctx)) {
            printf("gl-ref: FAIL a %dx%d context and pbuffer\n", k->w, k->h);
            fails++;
            continue;
        }
        if (i == 0) {
            gl_pfn_GetString gs = (gl_pfn_GetString)egl_proc("glGetString");
            printf("gl-ref: info %s, %s, %s\n", (const char *)gs(GL_VENDOR), (const char *)gs(GL_RENDERER),
                   (const char *)gs(GL_VERSION));
        }
        memset(&e, 0, sizeof e);
        if (k->samples) {
            const char *why = ms_open(k->w, k->h, k->samples, &e);
            int s;
            if (why) {
                printf("gl-ref: FAIL %s: %s\n", k->name, why);
                fails++;
                ms_close();
                make_current(dpy, NULL, NULL, NULL);
                destroy_surface(dpy, surf);
                destroy_context(dpy, ctx);
                continue;
            }
            printf("gl-ref: info %s: sample positions", k->name);
            for (s = 0; s < k->samples; s++) printf(" (%g, %g)", e.pos[s][0], e.pos[s][1]);
            printf("\n");
        }
        if (gls_bind(&e, ms_proc, NULL)) {
            printf("gl-ref: FAIL every entry the scenes call\n");
            fails++;
        }
        gls_bind_ext(&e, ms_proc, NULL);
        e.w = k->w;
        e.h = k->h;
        e.config = k->name;
        e.print = print;
        e.clamp_spec = 1;               /* Mesa: GL_CLAMP to the letter */
        e.dxt_card = 0;                 /* Mesa: the appendix's arithmetic, its thirds truncated */
        gls_run(&e, (const char *const *)(argv + 1), (unsigned)(argc - 1));
        checks += e.checks;
        fails += e.fails;
        ms_close();
        make_current(dpy, NULL, NULL, NULL);
        destroy_surface(dpy, surf);
        destroy_context(dpy, ctx);
    }
    fails -= nknown;
    printf("gl-ref: done: %u failure(s) of %u checks (%u known differences of Mesa)\n", fails, checks, nknown);
    return fails ? 1 : 0;
}
