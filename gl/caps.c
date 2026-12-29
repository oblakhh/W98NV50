/* SPDX-License-Identifier: MIT */
/*
 * caps.c - what nv50gl reports, and the test that allows each row
 * (rule 1 for GL, docs/history/plans/opengl-plan.md section 6).
 *
 * A limit (glGet of GL_MAX_*, the point size and line width ranges, ...)
 * and an extension (GL_EXTENSIONS, gl_drv_get_proc) are reported only
 * when the scene this table names passes on the card (gl-gpu, make
 * hw-test) and, from G2 on, in the guest (gltest). The scene names are
 * group/name of gl/tests/scenes.c. GL's core is a cap by version
 * (docs/history/plans/gl13-plan.md 3.1): GL_VERSION names GL_CORE_REPORTED
 * (below); a version that is built but not reported yet
 * (GL_CORE_BUILT) is in force under GL_OPT_EXT_TEST only, as a pending
 * row is (gl_caps_core); an entry not built yet is a stub that logs (4.7).
 *
 * G1: no extension (G7: the first, WGL_EXT_swap_control); the limits below are the ones the basic, xform,
 * raster and read scenes check. G5: GL_MAX_TEXTURE_SIZE after tex/max-size
 * passed on the card and in the guest (2026-11-15).
 *
 * G8: the extensions and limits it implemented wait in pending[] and
 * pending_limits[] until their scenes pass on the card and in the guest;
 * each row then moves into exts[] or limits[] in a commit of its own.
 * Under GL_OPT_EXT_TEST (gl-gpu and the host tests; gl32 has no switch
 * for it) a pending row works as if reported, so that the card's runs can
 * be made, except that GL_EXTENSIONS does not name it. In the guest a
 * row's gltest case runs on a build that has the row (each row's commit,
 * prepared apart), and the row is kept only when it passes there.
 *
 * G10: GL_NV_fog_distance, GL_EXT_texture_filter_anisotropic and
 * GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT wait in the pending tables the same
 * way (their rows prepared on the local branch g10-caps).
 *
 * G18: GL_EXT_texture_env_combine, GL_ARB_texture_env_combine,
 * GL_NV_texture_env_combine4, GL_EXT_texture_lod_bias and
 * GL_MAX_TEXTURE_LOD_BIAS_EXT the same way; their guest runs on one build
 * carrying all five rows. GL_SGIS_texture_lod and
 * GL_EXT_texture_edge_clamp after them (Unreal Tournament's renderer
 * sets GL_TEXTURE_MAX_LEVEL and GL_CLAMP_TO_EDGE without asking).
 *
 * G21 (Unreal Tournament 2003's lighting, coordinate generation and cube
 * maps): GL_MAX_LIGHTS, GL_ARB_texture_cube_map and
 * GL_MAX_CUBE_MAP_TEXTURE_SIZE_ARB the same way (their rows prepared on
 * the local branch g21-caps, re-done onto G18's); lighting, coordinate
 * generation and the texture matrix are GL 1.1's core and have no row.
 * G22: GL_EXT_rescale_normal after them (that game's renderer enables
 * GL_RESCALE_NORMAL without asking).
 *
 * Multisample pixel formats (docs/history/plans/msaa-plan.md WP0): the pixel
 * formats are rows too (pfs[], pending_pfs[]: gl_caps_pf, which gl32
 * offers), a row names the string it belongs to (GL_EXTENSIONS, the WGL
 * string of wglGetExtensionsStringARB/EXT, or both: gl_caps_wgl_string);
 * the plan's five rows and the nine formats with samples waited in
 * pending[] and pending_pfs[] until its MV step (2026-11-23).
 */
#include "gl_int.h"
#include "nv50core/version.h"
#include "board.h"           /* GL_RENDERER's board name */

/* after GL_VERSION's "1.4.0 ": the release (version.h), which games print
 * in their console ("1.4.0 W98NV50 0.10.0") */
#ifndef GL_BUILD_ID
#define GL_BUILD_ID W98NV50_NAME_STR " " W98NV50_VERSION_STR
#endif

/* GL's core as a cap (gl_int.h gl_caps_core; docs/history/plans/gl13-plan.md 3.1):
 * GL_CORE_REPORTED is the version GL_VERSION names, raised to 12 and to
 * 13 by a commit of this file alone after that plan's section 9 (V12, V13),
 * to 14 the same way after docs/history/plans/gl14-plan.md's section 9 (V14);
 * GL_CORE_BUILT the version whose features are built, raised by the merges
 * of the 1.3 plan's WP5 and WP8 and of the 1.4 plan's WP8 */
#define GL_CORE_REPORTED 14
/* a package's checks before its version is built (the 1.4 plan's WP1-WP7)
 * built gl/ with -DGL_CORE_BUILT=14 in a build directory of their own;
 * since WP8 1.4 is built: under GL_OPT_EXT_TEST it is in force */
#ifndef GL_CORE_BUILT
#define GL_CORE_BUILT    14
#endif
typedef char gl_core_check[GL_CORE_REPORTED <= GL_CORE_BUILT ? 1 : -1];

/* GL_VERSION's number: the version reported (1.2.1 rather than 1.2.0, as
 * the plan names it: the specification with its corrections) */
#if GL_CORE_REPORTED >= 14
#define GL_CORE_STR "1.4.0"
#elif GL_CORE_REPORTED >= 13
#define GL_CORE_STR "1.3.0"
#elif GL_CORE_REPORTED >= 12
#define GL_CORE_STR "1.2.1"
#else
#define GL_CORE_STR "1.1.0"
#endif

static const struct gl_limit limits[] = {
    { GL_MAX_MODELVIEW_STACK_DEPTH, 1, { 32.0f, 0.0f }, "xform/stacks" },
    { GL_MAX_PROJECTION_STACK_DEPTH, 1, { 2.0f, 0.0f }, "xform/stacks" },
    { GL_MAX_TEXTURE_STACK_DEPTH, 1, { 2.0f, 0.0f }, "xform/stacks" },
    { GL_MAX_VIEWPORT_DIMS, 2, { 8192.0f, 8192.0f }, "xform/viewport-max" },
    /* a 4096 x 4096 RGBA8 texture made, its corners and middle sampled;
     * 8192 refused (tex.c GL_TEX_MAX, the 13 levels of g3d_tex) */
    { GL_MAX_TEXTURE_SIZE, 1, { 4096.0f, 0.0f }, "tex/max-size" },
    /* wide and smooth points and lines (M5): sizes to GL_POINT_SIZE_TOP in
     * the card's sixteenths, widths to GL_LINE_WIDTH_MAX in its eighths
     * (wide/points, wide/lines; basic/points and basic/lines clamp to them;
     * the GL 1.1 completion: card B, the VM at 32 and 16 bpp) */
    { GL_POINT_SIZE_RANGE, 2, { 1.0f, GL_POINT_SIZE_TOP }, "wide/points" },
    { GL_POINT_SIZE_GRANULARITY, 1, { 0.0625f, 0.0f }, "wide/points" },
    { GL_LINE_WIDTH_RANGE, 2, { 1.0f, GL_LINE_WIDTH_MAX }, "wide/lines" },
    { GL_LINE_WIDTH_GRANULARITY, 1, { 0.125f, 0.0f }, "wide/lines" },
    /* vertices 1/100 of a pixel on either side of a pixel centre land as
     * GL's rule says; GL 1.1's minimum is 4 bits */
    { GL_SUBPIXEL_BITS, 1, { 4.0f, 0.0f }, "basic/centres" },
    /* four texture units (docs/history/plans/gl14-plan.md WP9, the owner's
     * decision of 2026-11-25): units 2 and 3 each with their own texture,
     * environment, combine and crossbar sources, coordinates by every path,
     * generation, matrix and attribute group (tex4; gl_units bounds it by
     * the shell's GlTexUnits; units 0 and 1 since G8, mtex/units;
     * V14: card B, the VM at 32 and 16 bpp) */
    { GL_MAX_TEXTURE_UNITS_ARB, 1, { (GLfloat)GL_TEX_UNITS, 0.0f }, "tex4/units" },
    /* six planes at once, each in eye coordinates
     * (G8, 2026-11-16: card B, the VM at 32 and 16 bpp) */
    { GL_MAX_CLIP_PLANES, 1, { 6.0f, 0.0f }, "clip/six" },
    /* the TSC's largest anisotropy (7 << 20, the HAL's MaxAnisotropy 16),
     * the level a 16:1 footprint samples at it (aniso/max, aniso/levels;
     * G10: card B, the VM at 32 and 16 bpp) */
    { GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, 1, { (GLfloat)GL_ANISO_MAX, 0.0f }, "aniso/max" },
    /* the TSC's bias field (13 bits, 8 of them the fraction: -16 .. 15
     * 255/256): a bias of 15 on a 7-level chain reaches its last level
     * from the first (lodbias/max;
     * G18: card B, the VM at 32 and 16 bpp) */
    { GL_MAX_TEXTURE_LOD_BIAS_EXT, 1, { GL_LOD_BIAS_MAX, 0.0f }, "lodbias/max" },
    /* eight lights at once, of every type, lit as GL 1.1 2.13.1 says
     * (light/eight; GL 1.1's minimum, gl_int.h GL_LIGHTS;
     * G21: card B, the VM at 32 and 16 bpp) */
    { GL_MAX_LIGHTS, 1, { (GLfloat)GL_LIGHTS, 0.0f }, "light/eight" },
    /* a cube map of 2048 x 2048 faces made, each face's corners and middle
     * sampled (cube/max-size; gl_int.h GL_CUBE_MAX;
     * G21: card B, the VM at 32 and 16 bpp) */
    { GL_MAX_CUBE_MAP_TEXTURE_SIZE_ARB, 1, { (GLfloat)GL_CUBE_MAX, 0.0f }, "cube/max-size" },
    /* the GL 1.1 completion's limits (docs/history/plans/gl11-plan.md 5; gl_int.h),
     * each scene on card B and in the VM at 32 and 16 bpp: lists nest 64
     * deep (WP1), the two attribute stacks hold 16 (WP2), the pixel maps
     * 256 entries (WP3), evaluator maps of order 30 (WP6), the name stack
     * 64 names (WP7) */
    { GL_MAX_LIST_NESTING, 1, { (GLfloat)GL_LIST_NESTING, 0.0f }, "lists/nesting" },
    { GL_MAX_ATTRIB_STACK_DEPTH, 1, { (GLfloat)GL_ATTRIB_DEPTH, 0.0f }, "attrib/depth" },
    { GL_MAX_CLIENT_ATTRIB_STACK_DEPTH, 1, { (GLfloat)GL_CATTRIB_DEPTH, 0.0f }, "attrib/client" },
    { GL_MAX_PIXEL_MAP_TABLE, 1, { (GLfloat)GL_PIXEL_MAP_MAX, 0.0f }, "drawpix/maps" },
    { GL_MAX_EVAL_ORDER, 1, { (GLfloat)GL_EVAL_ORDER, 0.0f }, "eval/order-max" },
    { GL_MAX_NAME_STACK_DEPTH, 1, { (GLfloat)GL_NAME_DEPTH, 0.0f }, "select/names" },
    /* GL 1.2 (docs/history/plans/gl13-plan.md 3.6; answered only while 1.2 is in
     * force, limit_core; GL_MAX_3D_TEXTURE_SIZE also while GL_EXT_texture3D
     * is reported): 512 x 16 x 16, 16 x 512 x 16 and 16 x 16 x 512 made and
     * sampled at their ends (tex3d/max-size); a glDrawRangeElements of
     * exactly these many (core12/range-max); the aliased ranges with the
     * values of GL_POINT_SIZE_RANGE and GL_LINE_WIDTH_RANGE, whose numbers
     * 1.2 names GL_SMOOTH_* (the rows above; wide/points and wide/lines
     * judge both forms). GL 1.3's GL_MAX_TEXTURE_UNITS and
     * GL_MAX_CUBE_MAP_TEXTURE_SIZE are the ARB rows' numbers above
     * (V12: card B, the VM at 32 and 16 bpp) */
    { GL_MAX_3D_TEXTURE_SIZE, 1, { (GLfloat)GL_3D_MAX, 0.0f }, "tex3d/max-size" },
    { GL_MAX_ELEMENTS_VERTICES, 1, { (GLfloat)GL_ELEMENTS_VMAX, 0.0f }, "core12/range-max" },
    { GL_MAX_ELEMENTS_INDICES, 1, { (GLfloat)GL_ELEMENTS_IMAX, 0.0f }, "core12/range-max" },
    { GL_ALIASED_POINT_SIZE_RANGE, 2, { 1.0f, GL_POINT_SIZE_TOP }, "wide/points" },
    { GL_ALIASED_LINE_WIDTH_RANGE, 2, { 1.0f, GL_LINE_WIDTH_MAX }, "wide/lines" },
};

/* implemented, not reported yet (above): a row waits here with the scene
 * that allows it and moves into limits[] once the scene passes on the
 * card and in the guest (the GL 1.1 completion's limits waited here from
 * its WP0 until its guest run, the four texture units from the 1.4 plan's
 * WP9 until its V14). Under GL_OPT_EXT_TEST a row here replaces
 * limits[]' row of the same name (gl_caps_limit looks here first), and a
 * row whose scene shows less is changed first. */
static const struct gl_limit pending_limits[] = {
    { 0, 0, { 0.0f, 0.0f }, NULL },     /* ends with a NULL test */
};

/* the version a limit's name belongs to (11: GL 1.1's or an extension's):
 * a later one answers only while its version is in force, pending or
 * reported (gl_caps_core) */
static u32 limit_core(GLenum pname)
{
    switch (pname) {
    case GL_MAX_3D_TEXTURE_SIZE: case GL_MAX_ELEMENTS_VERTICES: case GL_MAX_ELEMENTS_INDICES:
    case GL_ALIASED_POINT_SIZE_RANGE: case GL_ALIASED_LINE_WIDTH_RANGE:
        return 12;
    }
    return 11;
}

static int ext_test(void)
{
    return (gl_scr.options & GL_OPT_EXT_TEST) != 0;
}

/* GL_OPT_CORE_ONLY (gl_os.h): no extension row is reported or pending */
static int core_only(void)
{
    return (gl_scr.options & GL_OPT_CORE_ONLY) != 0;
}

/* is a limit's name taken: its version in force, or for a name an
 * extension row has (some with a later version's number), the row or
 * that version (gl_int.h's gates) */
static int limit_taken(GLenum pname)
{
    switch (pname) {
    case GL_MAX_3D_TEXTURE_SIZE: return gl_has_tex3d();        /* also GL_EXT_texture3D's (_EXT) */
    case GL_MAX_TEXTURE_UNITS: return gl_has_mtex();           /* GL_ARB_multitexture's, 1.3's */
    case GL_MAX_CUBE_MAP_TEXTURE_SIZE: return gl_has_cube();   /* GL_ARB_texture_cube_map's, 1.3's */
    case GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT: return gl_caps_has_ext("GL_EXT_texture_filter_anisotropic");
    case GL_MAX_TEXTURE_LOD_BIAS_EXT: return gl_has_lod_bias();     /* GL_EXT_texture_lod_bias's, 1.4's */
    }
    return gl_caps_core(limit_core(pname));
}

/* gl_int.h gl_units: GL_MAX_TEXTURE_UNITS's row (the pending one under
 * GL_OPT_EXT_TEST), at most the shell's gl_os.tex_units where it is 2 or
 * more (GlTexUnits, for the A/B runs of docs/history/plans/gl14-plan.md section
 * 8), at most GL_TEX_UNITS; 2 where multitexture is not in force (no
 * entry names a unit then) */
u32 gl_caps_units(void)
{
    const struct gl_limit *l = gl_caps_limit(GL_MAX_TEXTURE_UNITS);
    u32 n = l ? (u32)l->v[0] : 2u, m = gl_scr.os.tex_units;
    if (m >= 2 && m < n) n = m;
    return n > GL_TEX_UNITS ? GL_TEX_UNITS : n;
}

const struct gl_limit *gl_caps_limit(GLenum pname)
{
    u32 i;
    if (!limit_taken(pname)) return NULL;
    if (ext_test())
        for (i = 0; pending_limits[i].test; i++)
            if (pending_limits[i].pname == pname) return &pending_limits[i];
    for (i = 0; i < sizeof limits / sizeof limits[0]; i++)
        if (limits[i].pname == pname) return &limits[i];
    return NULL;
}

/* Extensions. A row is { name, the scene that allows it, its functions
 * outside gl/gen/glext.in }; the extension string is built from the rows
 * (under 1024 bytes: docs/history/plans/s3tc-plan.md D4, the copy Quake III 1.11
 * and Wolfenstein's multiplayer make of it; under 512 until that plan's
 * WP0), and gl_caps_get_proc hands out only the entries
 * of a reported row: a GL row's from glext.in (the entries name their
 * extension there), a WGL row's from its procs (wgl functions are not in
 * the generated table). */
struct gl_ext_proc { const char *name; gl_proc proc; };
/* which string names a row (docs/history/plans/msaa-plan.md 3.3): GL_EXTENSIONS
 * (the default, 0), the WGL string of wglGetExtensionsStringARB/EXT
 * (gl_caps_wgl_string), or both (WGL_EXT_swap_control: Quake 2 and the
 * Serious Engine look for it in GL_EXTENSIONS: the plan's P-D7, WP0's reading) */
#define X_GL   0u
#define X_WGL  1u
#define X_BOTH 2u
/* a row's switch: GL_EXT_SW_PAL is in force only with GL_OPT_PAL (gl32's
 * PalTextures, docs/history/plans/paletted.md 3.2). GL_EXT_SW_GIVE: a name left
 * out of GL_EXTENSIONS while a GL_EXT_SW_PAL row is named there, its
 * feature still in force, so that the string keeps to the Unreal
 * engine's 999 bytes (gl/design.md 7) */
#define GL_EXT_SW_PAL  1u
#define GL_EXT_SW_GIVE 2u
struct gl_ext { const char *name; const char *test; const struct gl_ext_proc *procs; u32 str; u32 sw; };
static const struct gl_ext_proc swap_control_procs[] = {
    { "wglSwapIntervalEXT", (gl_proc)gl_wglSwapIntervalEXT },
    { "wglGetSwapIntervalEXT", (gl_proc)gl_wglGetSwapIntervalEXT },
    { NULL, NULL },
};
/* is a row in force by its switch (GL_EXT_SW_PAL: GL_OPT_PAL) */
static int switched_on(const struct gl_ext *x)
{
    return !(x->sw & GL_EXT_SW_PAL) || (gl_scr.options & GL_OPT_PAL);
}

static const struct gl_ext exts[] = {
    /* the interval's state on the card and in the guest; what it does to
     * the swap in the guest: gltest swap's interval cases at 0, 1 and 2
     * (G7, 2026-11-15). In GL_EXTENSIONS, where Quake 2 and the Serious
     * Engine look for it (Quake III asks for its function by address) */
    { "WGL_EXT_swap_control", "swap/interval", swap_control_procs, X_BOTH, 0 },
    /* two units through glActiveTextureARB, glClientActiveTextureARB and
     * glMultiTexCoord*ARB: every pair of environment modes, unit 1
     * alone, each unit's coordinates and state (mtex;
     * G8, 2026-11-16: card B, the VM at 32 and 16 bpp) */
    { "GL_ARB_multitexture", "mtex", NULL, X_GL, 0 },
    /* GL_ADD on the six base formats and on unit 1 (envadd;
     * G8, 2026-11-16: card B, the VM at 32 and 16 bpp) */
    { "GL_EXT_texture_env_add", "envadd", NULL, X_GL, 0 },
    /* glLockArraysEXT/glUnlockArraysEXT: locked arrays copied once, the
     * same pictures as unlocked, Quake III's colours enabled after the
     * lock, a repointed array, the errors (cva;
     * G8, 2026-11-16: card B, the VM at 32 and 16 bpp) */
    { "GL_EXT_compiled_vertex_array", "cva", NULL, X_GL, 0 },
    /* GL_BGR_EXT, GL_BGRA_EXT in glTexImage2D, glTexSubImage2D and
     * glReadPixels (bgra; G8, 2026-11-16: card B, the VM at 32 and 16 bpp) */
    { "GL_EXT_bgra", "bgra", NULL, X_GL, 0 },
    /* glDrawRangeElements and its EXT name: six primitives, a range
     * whose end is below its start (arrays/range;
     * G8, 2026-11-16: card B, the VM at 32 and 16 bpp) */
    { "GL_EXT_draw_range_elements", "arrays/range", NULL, X_GL, 0 },
    /* GL_FOG_DISTANCE_MODE_NV in glFog and glGet: EYE_RADIAL_NV on a
     * plane in small quads, EYE_PLANE's signed z in front of and across
     * the eye plane, EYE_PLANE_ABSOLUTE_NV (the default), the errors
     * (fogdist; G10: card B, the VM at 32 and 16 bpp) */
    { "GL_NV_fog_distance", "fogdist", NULL, X_GL, 0 },
    /* GL_TEXTURE_MAX_ANISOTROPY_EXT per texture: the level 16:1, 4:1
     * and 4:4 footprints sample at 1, 2, 4 and 16, the state, the
     * driver's forced 16 (aniso, gl-gpu's forced run, gltest
     * aniso:forced; G10: card B, the VM at 32 and 16 bpp) */
    { "GL_EXT_texture_filter_anisotropic", "aniso", NULL, X_GL, 0 },
    /* GL_COMBINE as a unit's environment: the six functions, the four
     * sources, the colour and alpha operands, GL_RGB_SCALE and
     * GL_ALPHA_SCALE 1, 2, 4 on each function, on one unit and on two, the
     * state and the errors (combine;
     * G18: card B, the VM at 32 and 16 bpp). One implementation under both
     * names: the EXT one's numbers are the ARB one's, which adds
     * GL_SUBTRACT and the operands the EXT one leaves out */
    { "GL_EXT_texture_env_combine", "combine", NULL, X_GL, 0 },
    { "GL_ARB_texture_env_combine", "combine", NULL, X_GL, 0 },
    /* GL_COMBINE4_NV: GL_ADD and GL_ADD_SIGNED as Arg0 Arg1 + Arg2 Arg3,
     * the fourth source and operand, GL_ZERO and GL_TEXTUREn_ARB as
     * sources (combine4;
     * G18: card B, the VM at 32 and 16 bpp) */
    { "GL_NV_texture_env_combine4", "combine4", NULL, X_GL, 0 },
    /* GL_TEXTURE_LOD_BIAS_EXT of each unit: the level a 2:1 and a 4:1
     * footprint sample at biases between -2 and the maximum, each unit
     * its own, the state (lodbias;
     * G18: card B, the VM at 32 and 16 bpp) */
    { "GL_EXT_texture_lod_bias", "lodbias", NULL, X_GL, 0 },
    /* GL_TEXTURE_BASE_LEVEL, GL_TEXTURE_MAX_LEVEL, GL_TEXTURE_MIN_LOD and
     * GL_TEXTURE_MAX_LOD (GL 1.2's numbers): a chain of four levels that is
     * complete under a maximum level, the level sampled from a base
     * level, the clamps, the state (texlod;
     * G18: card B, the VM at 32 and 16 bpp) */
    { "GL_SGIS_texture_lod", "texlod", NULL, X_GL, GL_EXT_SW_GIVE },
    /* GL_CLAMP_TO_EDGE as a wrap mode: the edge texels on s, on t and on
     * both under NEAREST and LINEAR, whatever GL_CLAMP is taken as (edge;
     * G18: card B, the VM at 32 and 16 bpp) */
    { "GL_EXT_texture_edge_clamp", "edge", NULL, X_GL, 0 },
    /* GL_TEXTURE_CUBE_MAP_ARB's binding, enable and six face targets, cube
     * completeness, the face a direction picks and its orientation, the
     * REFLECTION_MAP_ARB and NORMAL_MAP_ARB generation (cube; for
     * Unreal Tournament 2003's specular cube maps;
     * G21: card B, the VM at 32 and 16 bpp) */
    { "GL_ARB_texture_cube_map", "cube", NULL, X_GL, 0 },
    /* GL_RESCALE_NORMAL_EXT: the normals times 1 / sqrt(m31^2 + m32^2 +
     * m33^2) of the inverse modelview, lit like normalised ones under a
     * uniform scale and unlike them under another (light/rescale; Unreal
     * Tournament 2003's renderer enables it without asking;
     * G22: card B, the VM at 32 and 16 bpp) */
    { "GL_EXT_rescale_normal", "light/rescale", NULL, X_GL, 0 },
    /* 3D textures under GL 1.2's numbers with glTexImage3DEXT and
     * glTexSubImage3DEXT (glext.in): slices, filtering on r, chains, the
     * wrap on r, sub-images, copies, read-back, proxies, the attribute
     * stacks, lists, the errors, the largest size (tex3d; docs/history/plans/gl13-plan.md
     * WP3; V12: card B, the VM at 32 and 16 bpp) */
    { "GL_EXT_texture3D", "tex3d", NULL, X_GL, 0 },
    /* GL_LIGHT_MODEL_COLOR_CONTROL_EXT: the specular term added after
     * texturing, single colour as before, two-sided lighting, fog after the
     * sum, flat shading, colour material, the state (spec; WP4;
     * V12: card B, the VM at 32 and 16 bpp) */
    { "GL_EXT_separate_specular_color", "spec", NULL, X_GL, 0 },
    /* GL_DOT3_RGB_ARB and GL_DOT3_RGBA_ARB as combine functions: 4 (a - 0.5)
     * . (b - 0.5) into every channel (RGBA: alpha too, the alpha function
     * ignored), under the RGB and alpha scales, on unit 1, the errors
     * (tex13/dot3-*; docs/history/plans/gl13-plan.md WP7;
     * V13: card B, the VM at 32 and 16 bpp) */
    { "GL_ARB_texture_env_dot3", "tex13/dot3-rgb", NULL, X_GL, 0 },
    /* GL_CLAMP_TO_BORDER_ARB on s, t and r: the border colour beyond the
     * edge under NEAREST and LINEAR, each base format's border colour, mip
     * levels, 1D, 3D and cube map faces, GlClampSpec, the state
     * (tex13/border-*; WP7; V13: card B, the VM at 32 and 16 bpp) */
    { "GL_ARB_texture_border_clamp", "tex13/border-2d", NULL, X_GL, 0 },
    /* glCompressedTexImage1D/2D/3DARB, glCompressedTexSubImage1D/2D/3DARB
     * and glGetCompressedTexImageARB: GL 1.3's compressed entries under
     * their ARB names, its enums by version; raw DXT images on 2D and cube
     * map targets, sub-images at block offsets, the read-back, the level
     * queries, proxies, lists, the errors (s3tc/arb-names and the raw
     * s3tc scenes; docs/history/plans/s3tc-plan.md; VS: card B, the VM at 32 and
     * 16 bpp) */
    { "GL_ARB_texture_compression", "s3tc/arb-names", NULL, X_GL, 0 },
    /* the four formats (RGB and RGBA DXT1, DXT3, DXT5) as raw blocks and
     * encoded from images by glTexImage2D, glCopyTexImage2D and the
     * sub-image calls, decoded by the card's rule for glGetTexImage; the
     * generic GL_COMPRESSED_RGB and _RGBA as RGB DXT1 and DXT5;
     * GL_NUM_COMPRESSED_TEXTURE_FORMATS 3 (s3tc; VS: card B, the VM at 32
     * and 16 bpp) */
    { "GL_EXT_texture_compression_s3tc", "s3tc/formats", NULL, X_GL, 0 },
    /* GL_RGB_S3TC and GL_RGB4_S3TC as RGB DXT1, GL_RGBA_S3TC and
     * GL_RGBA4_S3TC as DXT3, by the image commands and the compressed ones,
     * the internal format answered as given (s3tc/s3-names; the Quake III
     * engine's games look for this name only; VS: card B, the VM at 32 and
     * 16 bpp) */
    { "GL_S3_s3tc", "s3tc/s3-names", NULL, X_GL, 0 },
    /* wglGetExtensionsStringARB (gl32/wgl.c, answered by DrvGetProcAddress
     * while this row is in force): the WGL string (gl_caps_wgl_string), the
     * same with a context current, with none and after the last one went,
     * NULL for no DC; GL_EXTENSIONS keeps no WGL name but
     * WGL_EXT_swap_control (wgl:strings; docs/history/plans/msaa-plan.md MV,
     * 2026-11-23: the VM at 32 and 16 bpp, gltest wgl 163 and 164 checks) */
    { "WGL_ARB_extensions_string", "wgl:strings", NULL, X_WGL, 0 },
    /* wglGetExtensionsStringEXT: the same string (wgl:strings; MV,
     * 2026-11-23: the VM at 32 and 16 bpp) */
    { "WGL_EXT_extensions_string", "wgl:strings", NULL, X_WGL, 0 },
    /* wglGetPixelFormatAttribivARB, wglGetPixelFormatAttribfvARB and
     * wglChoosePixelFormatARB (gl32/wgl.c over gl/pf.c) with no context
     * current: every attribute of every format against its descriptor, the
     * count (also for format 0), the errors (wgl:attribs), Mesa's matching
     * and order with the requests of NeHe 46, Soldier of Fortune II and the
     * Serious Engine (wgl:choose), the dummy window's flow (wgl:flow; MV,
     * 2026-11-23: the VM at 32 and 16 bpp) */
    { "WGL_ARB_pixel_format", "wgl:attribs", NULL, X_WGL, 0 },
    /* WGL_SAMPLE_BUFFERS_ARB and WGL_SAMPLES_ARB of the nine formats with
     * samples (pfs[]): the queries on each format's drawable (msaa/buffers;
     * MV, 2026-11-23: card B, gl-gpu's seven multisample configurations;
     * the VM at 32 and 16 bpp, gltest msaa:2/4/8 and wgl:set) */
    { "WGL_ARB_multisample", "msaa/buffers", NULL, X_WGL, 0 },
    /* glSampleCoverageARB (glext.in, derived from GL 1.3's glSampleCoverage;
     * the enums are GL 1.3's) and the multisample state with an effect on a
     * drawable of a format with samples: GL_MULTISAMPLE, the coverage mask,
     * alpha to coverage and to one, smoothing, points, clears, reads and
     * copies (the msaa group; MV, 2026-11-23: card B, the whole gl-gpu 0
     * failures of 29110 checks; the VM at 32 and 16 bpp, gltest msaa:2/4/8
     * 5321 and 5319 checks each, fsaa:forced 15991 and 15983) */
    { "GL_ARB_multisample", "msaa/buffers", NULL, X_GL, 0 },
    /* GL 1.4's names (docs/history/plans/gl14-plan.md section 2) but
     * GL_IBM_texture_mirrored_repeat (pending[], below), each the same code
     * as its core feature (gl_int.h's gl_has_* gates), its entries
     * glext.in's EXT/ARB names, in this order (GL_EXTENSIONS 984 bytes; the
     * SGIX pair last, so that a program that cuts the string loses only
     * them, and the next to give way). WP1 (V14: card B, the VM at 32 and 16 bpp, msaa:2/4/8,
     * fsaa:forced): glBlendColorEXT and the four constant factors as
     * source and destination (blend14/color); GL_MIN and GL_MAX, the
     * factors ignored (blend14/minmax); the two subtractions clamped at 0
     * (blend14/subtract, blend14/revsubtract); colour and alpha factors
     * apart, SRC_ALPHA_SATURATE as alpha 1 (blend14/separate); GL_SRC_COLOR
     * and its complement as source factors, GL_DST_COLOR and its complement
     * as destination factors (blend14/square) */
    { "GL_EXT_blend_color", "blend14/color", NULL, X_GL, 0 },
    { "GL_EXT_blend_minmax", "blend14/minmax", NULL, X_GL, 0 },
    { "GL_EXT_blend_subtract", "blend14/subtract", NULL, X_GL, 0 },
    { "GL_EXT_blend_func_separate", "blend14/separate", NULL, X_GL, 0 },
    { "GL_NV_blend_square", "blend14/square", NULL, X_GL, GL_EXT_SW_GIVE },
    /* GL_INCR_WRAP and GL_DECR_WRAP across 255 and 0, under write masks,
     * a volume counted in two passes (swrap; WP1; V14) */
    { "GL_EXT_stencil_wrap", "swrap", NULL, X_GL, 0 },
    /* the sixteen glWindowPos*ARB: the depth range, the colours with
     * lighting on, the coordinates without generation or matrix, the
     * distance, bitmaps, pixels, selection, lists (wpos; WP1; V14) */
    { "GL_ARB_window_pos", "wpos", NULL, X_GL, GL_EXT_SW_GIVE },
    /* glMultiDrawArraysEXT and glMultiDrawElementsEXT: each index type,
     * zero counts, locked arrays, lists, the errors (mdraw; WP1; V14) */
    { "GL_EXT_multi_draw_arrays", "mdraw", NULL, X_GL, 0 },
    /* GL_MIRRORED_REPEAT on s, t, both and r, 1D, nearest and linear
     * across the seams, under GlClampSpec (tex14/mirror; WP2; V14) */
    { "GL_ARB_texture_mirrored_repeat", "tex14/mirror", NULL, X_GL, 0 },
    /* GL_TEXTUREn as combine sources: a unit reading another's texture,
     * both swapped, alpha sources, a disabled source unit (tex14/crossbar,
     * also at two units; WP2; V14) */
    { "GL_ARB_texture_env_crossbar", "tex14/crossbar", NULL, X_GL, 0 },
    /* glPointParameterf(v)ARB and EXT: linear and quadratic attenuation
     * against 3.3 in doubles, the clamps, smooth points, polygon mode,
     * formats with samples (point14; WP4; V14) */
    { "GL_ARB_point_parameters", "point14/atten", NULL, X_GL, 0 },
    { "GL_EXT_point_parameters", "point14/atten", NULL, X_GL, 0 },
    /* the seventeen EXT entries and GL_COLOR_SUM: the current colour and
     * arrays of every type, lighting, after the stages and before fog,
     * flat, the raster position, immediate mode, lists (scolor; WP5;
     * V14) */
    { "GL_EXT_secondary_color", "scolor/sum", NULL, X_GL, 0 },
    /* the five EXT entries and GL_FOG_COORDINATE_SOURCE_EXT: linear, exp
     * and exp2 from the attribute, interpolated, no absolute value,
     * arrays, the raster position, lists (fogcoord; WP5; V14) */
    { "GL_EXT_fog_coord", "fogcoord/coord", NULL, X_GL, 0 },
    /* GL_GENERATE_MIPMAP_SGIS: each storage against a box filter, 1D, 3D,
     * cube faces, sub-images, copies, base and maximum level, S3TC,
     * depth, proxies (genmip; WP6; V14) */
    { "GL_SGIS_generate_mipmap", "genmip/2d", NULL, X_GL, 0 },
    /* the depth formats stored as 32-bit floats, GL_DEPTH_TEXTURE_MODE
     * under each environment, uploads of every type, copies from drawn
     * depths, levels, proxies (depthtex; WP7; V14) */
    { "GL_ARB_depth_texture", "depthtex/sample", NULL, X_GL, 0 },
    /* the compare by the sampler: LEQUAL and GEQUAL at the exact boundary,
     * linear, projected shadows, the reference clamped, the border, unit
     * 1, under forced FSAA (shadow; WP7; V14) */
    { "GL_ARB_shadow", "shadow/compare", NULL, X_GL, 0 },
    /* the same formats and compare under the SGIX names (shadow/sgix;
     * WP7; V14) */
    { "GL_SGIX_depth_texture", "shadow/sgix", NULL, X_GL, 0 },
    { "GL_SGIX_shadow", "shadow/sgix", NULL, X_GL, 0 },
    /* 8-bit paletted textures (docs/history/plans/paletted.md S7, S10; pal.c), in
     * force only while PalTextures is on: the colour index formats, the
     * texture's colour table, glColorTableEXT, glColorSubTableEXT (P's
     * own, G1), glGetColorTableEXT and the two parameter queries; indices
     * through tables of every base format and width, sub-images, levels,
     * the 1D, 3D and cube targets, the queries, errors and lists (paltex;
     * the 8800 GT, the VM at 32 and 16 bpp) */
    { "GL_EXT_paletted_texture", "paltex/basic", NULL, X_GL, GL_EXT_SW_PAL },
    /* the shared table over a texture's own while its enable is on, one
     * change converting each texture drawn after it once, the enable's
     * groups, Quake II's way (shpal; S8, S10: the 8800 GT, the VM at 32
     * and 16 bpp) */
    { "GL_EXT_shared_texture_palette", "shpal/basic", NULL, X_GL, GL_EXT_SW_PAL },
    { NULL, NULL, NULL, X_GL, 0 },         /* ends with a NULL name */
};

/* implemented, not reported yet (above). Since docs/history/plans/gl13-plan.md
 * WP0 also, ahead of their code, the four names GL 1.2 and 1.3 add to
 * GL_EXTENSIONS (its section 2): each is the same code as its core
 * feature under the row, reported when its scenes pass on the card and in
 * the guest, whatever the version (GL 1.2's two moved to exts[] in V12,
 * GL 1.3's two in V13). Since docs/history/plans/s3tc-plan.md WP0 the three S3TC
 * rows (its section 2), ahead of their code: GL_ARB_texture_compression
 * (the seven ARB entry names of glext.in; its enums are GL 1.3's),
 * GL_EXT_texture_compression_s3tc (the four formats of texcomp.c's table,
 * the generic RGB and RGBA formats compressed) and GL_S3_s3tc (its four
 * names), each moved into exts[] in a commit of its own in the plan's VS
 * step (gl_int.h gl_has_tc_arb, gl_has_s3tc, gl_has_s3names). Since
 * docs/history/plans/msaa-plan.md WP0 its five rows (its section 2), ahead of their
 * code: WGL_ARB_extensions_string, WGL_EXT_extensions_string and
 * WGL_ARB_pixel_format (their functions gl32's, answered by
 * DrvGetProcAddress while a row is in force), WGL_ARB_multisample and
 * GL_ARB_multisample, each moved into exts[] in a commit of its own in
 * the plan's MV step, the nine formats with samples into pfs[] in one.
 * Since docs/history/plans/gl14-plan.md WP0 the twenty names of GL 1.4's features
 * (its section 2), ahead of their code: each the same code as its core
 * feature (gl_int.h's gl_has_* gates: its rows or version 14), its entries
 * glext.in's EXT/ARB names; they moved into exts[] in that plan's V14
 * step, in their order, but GL_IBM_texture_mirrored_repeat (GL_EXTENSIONS
 * grew from 571 to 984 bytes). A pending row works only under
 * GL_OPT_EXT_TEST and is not named in GL_EXTENSIONS */
static const struct gl_ext pending[] = {
    /* the same code as GL_ARB_texture_mirrored_repeat's row (tex14/mirror),
     * not named: with it GL_EXTENSIONS is 1015 bytes, and Unreal
     * Tournament 436's and Deus Ex 1.112fm's OpenGLDrv fault in their
     * start-up once they have logged "GL_EXTENSIONS : " and the string
     * (the reference VM, 2026-11-27: 1015 bytes fault, 984 and 978 run;
     * docs/software.md "The `GL_EXTENSIONS` bound of the Unreal engine"); no program here
     * asks for the IBM name */
    { "GL_IBM_texture_mirrored_repeat", "tex14/mirror", NULL, X_GL, 0 },
    { NULL, NULL, NULL, X_GL, 0 },
};

/* 1023 characters and the terminator (D4): the string as Quake III 1.11 and
 * Wolfenstein 1.0's multiplayer copy it whole (Q_strncpyz into 1024 bytes;
 * the other Quake III-engine games copy more or keep the pointer) */
static GLubyte ext_string[1024];

const GLubyte *gl_caps_string(GLenum name)
{
    switch (name) {
    case GL_VENDOR: return (const GLubyte *)W98NV50_NAME_STR;
    case GL_RENDERER: {
        /* the board by its PCI device ID (core/board.c), on the G92 alone (the
         * core's gate); the GTS 250's string is the one programs have matched
         * since the first release ("geforce": docs/software.md, Return to
         * Castle Wolfenstein) */
        static char renderer[80];
        char board[40];
        const char *s = W98NV50_NAME_STR " ";
        u32 n = 0;
        while (*s) renderer[n++] = *s++;
        s = nv50_board_name(gl_scr.os.pci_id, 0x92u, board, sizeof board);
        while (*s && n + 8 < sizeof renderer) renderer[n++] = *s++;
        for (s = " (NV92)"; *s; s++) renderer[n++] = *s;
        renderer[n] = 0;
        return (const GLubyte *)renderer;
    }
    case GL_VERSION: return (const GLubyte *)(GL_CORE_STR " " GL_BUILD_ID);
    case GL_EXTENSIONS: {
        u32 i, n = 0, give = 0;
        for (i = 0; exts[i].name; i++)
            if ((exts[i].sw & GL_EXT_SW_PAL) && switched_on(&exts[i])) give = 1;
        for (i = 0; exts[i].name && !core_only(); i++) {
            const char *s = exts[i].name;
            if (exts[i].str == X_WGL || !switched_on(&exts[i])) continue;  /* the WGL string's alone; a switch off */
            if (give && (exts[i].sw & GL_EXT_SW_GIVE)) continue;           /* room for the paletted rows */
            while (*s && n + 2 < sizeof ext_string) ext_string[n++] = (GLubyte)*s++;
            ext_string[n++] = ' ';
        }
        ext_string[n] = 0;
        return ext_string;
    }
    }
    return NULL;
}

static int same(const char *a, const char *b)
{
    while (*a && *a == *b) a++, b++;
    return *a == *b;
}

/* a before b in byte order */
static int before(const char *a, const char *b)
{
    while (*a && *a == *b) a++, b++;
    return (unsigned char)*a < (unsigned char)*b;
}

/* The WGL string (wglGetExtensionsStringARB and _EXT; docs/history/plans/msaa-plan.md
 * 3.3): the reported rows that name it, in byte order as Mesa's ICD lists
 * its own (stw_ext_extensionsstring.c), one space between two names, none
 * at the end. As GL_EXTENSIONS it names reported rows only, also under
 * GL_OPT_EXT_TEST, and none under GL_OPT_CORE_ONLY. With the plan's five
 * names 113 bytes */
static char wgl_string[256];

const char *gl_caps_wgl_string(void)
{
    const char *last = "";
    u32 n = 0, i;
    for (;;) {
        const char *next = NULL;
        for (i = 0; exts[i].name && !core_only(); i++)
            if (exts[i].str != X_GL && before(last, exts[i].name) && (!next || before(exts[i].name, next)))
                next = exts[i].name;
        if (!next) break;
        if (n && n + 1 < sizeof wgl_string) wgl_string[n++] = ' ';
        for (i = 0; next[i] && n + 1 < sizeof wgl_string; i++) wgl_string[n++] = next[i];
        last = next;
    }
    wgl_string[n] = 0;
    return wgl_string;
}

/* Pixel formats (rule 1; docs/history/plans/msaa-plan.md 2, P-D1): the rows the
 * shell offers, numbered from 1 in this order (DrvDescribePixelFormat). The
 * buffers underneath the plain formats are the same (Z32_FLOAT with
 * stencil); the descriptors differ so that ChoosePixelFormat and the
 * games' own scoring find an exact match (gl/design.md 9). The three plain
 * formats: depth test, stencil counting, destination alpha blending
 * (gltest pf; moved here from gl32/icd.c by the plan's WP0) */
static const struct gl_pf pfs[] = {
    { 24, 8, 0, "pf" },
    { 24, 0, 0, "pf" },
    { 16, 0, 0, "pf" },
    /* the nine with samples, each the twin of a plain one (the same
     * descriptor: it has no field for samples), after the plain ones
     * (P-D1), at 2, 4 and 8 samples (P-D2): the msaa group on the card
     * (gl-gpu's seven multisample configurations) and in the guest on
     * formats 4 to 12 (gltest msaa:2/4/8 and wgl:set; the plan's MV,
     * 2026-11-23: card B, the whole gl-gpu 0 failures of 29110 checks; the
     * VM at 32 and 16 bpp, 0 failures, OPENGL32.DLL lists 36 formats, 12
     * the ICD's, and ChoosePixelFormat's picks stay 1 and 3) */
    { 24, 8, 2, "msaa" }, { 24, 0, 2, "msaa" }, { 16, 0, 2, "msaa" },
    { 24, 8, 4, "msaa" }, { 24, 0, 4, "msaa" }, { 16, 0, 4, "msaa" },
    { 24, 8, 8, "msaa" }, { 24, 0, 8, "msaa" }, { 16, 0, 8, "msaa" },
};

/* implemented, not offered yet: none (the nine formats with samples
 * waited here from docs/history/plans/msaa-plan.md WP0 until its MV step, counted
 * only under GL_OPT_EXT_TEST). A pending format is counted after pfs[]
 * under that option, and moves into pfs[] in a commit of this file alone */
static const struct gl_pf pending_pfs[] = {
    { 0, 0, 0, NULL },                  /* ends with a NULL test */
};

u32 gl_caps_pf_count(void)
{
    u32 n = sizeof pfs / sizeof pfs[0], i;
    if (ext_test())
        for (i = 0; pending_pfs[i].test; i++) n++;
    return n;
}

const struct gl_pf *gl_caps_pf(u32 i)
{
    u32 plain = sizeof pfs / sizeof pfs[0];
    if (i < 1 || i > gl_caps_pf_count()) return NULL;
    return i <= plain ? &pfs[i - 1] : &pending_pfs[i - 1 - plain];
}

int gl_caps_core(u32 v)
{
    return v <= GL_CORE_REPORTED || (ext_test() && v <= GL_CORE_BUILT);
}

int gl_caps_has_ext(const char *name)
{
    u32 i;
    const char *bar;
    /* glext.in's column of several names joined by '|' (an entry that is
     * a core one and an extension's, glDrawRangeElements): any of them */
    for (bar = name; *bar && *bar != '|'; bar++)
        ;
    if (*bar) {
        char one[64];
        u32 n = (u32)(bar - name);
        if (n >= sizeof one) return 0;
        for (i = 0; i < n; i++) one[i] = name[i];
        one[n] = 0;
        return gl_caps_has_ext(one) || gl_caps_has_ext(bar + 1);
    }
    /* glext.in's column for the core entries (gl_caps_get_proc) */
    if (same(name, "GL_VERSION_1_2")) return gl_caps_core(12);
    if (same(name, "GL_VERSION_1_3")) return gl_caps_core(13);
    if (same(name, "GL_VERSION_1_4")) return gl_caps_core(14);
    if (core_only()) return 0;
    for (i = 0; exts[i].name; i++)
        if (same(exts[i].name, name)) return switched_on(&exts[i]);
    if (ext_test())
        for (i = 0; pending[i].name; i++)
            if (same(pending[i].name, name)) return switched_on(&pending[i]);
    return 0;
}

static gl_proc row_proc(const struct gl_ext *rows, const char *name)
{
    u32 i, k;
    for (i = 0; rows[i].name; i++)
        for (k = 0; rows[i].procs && rows[i].procs[k].name; k++)
            if (same(rows[i].procs[k].name, name)) return rows[i].procs[k].proc;
    return NULL;
}

gl_proc gl_caps_get_proc(const char *name)
{
    u32 i;
    gl_proc p;
    if (!name) return NULL;
    for (i = 0; gl_ext_names[i]; i++)
        if (same(gl_ext_names[i], name)) return gl_caps_has_ext(gl_ext_exts[i]) ? gl_ext_table[i] : NULL;
    if (core_only()) return NULL;
    if ((p = row_proc(exts, name)) != NULL) return p;
    return ext_test() ? row_proc(pending, name) : NULL;
}

const GLubyte *gli_GetString(struct gl_context *c, GLenum name)
{
    const GLubyte *s;
    if (c->in_begin) {
        gl_error(c, GL_INVALID_OPERATION);
        return NULL;
    }
    if (!(s = gl_caps_string(name))) gl_error(c, GL_INVALID_ENUM);
    return s;
}
