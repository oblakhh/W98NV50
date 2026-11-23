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
 *                                         stencil 8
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
 * target order differently (known[]).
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
    { "compat/unit-numbers ", "Mesa takes any glMultiTexCoordARB target's low 3 bits and has 8 units (gl/: 2, unit numbers 0 and 1 only)" },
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
    { "tex3d/errors format GL_DEPTH_COMPONENT", "Mesa raises GL_INVALID_OPERATION (later versions' depth textures); "
                                                "1.2.1 3.8.1 knows no such format: GL_INVALID_ENUM" },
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
    printf("gl-ref: %s\n", line);
}

static gl_proc proc(void *ctx, const char *name)
{
    (void)ctx;
    return (gl_proc)egl_proc(name);         /* both function pointer types */
}

struct config { int w, h; const char *name; };
static const struct config configs[] = {
    { 64, 48, "64x48 rgba8 d24s8 llvmpipe" },
    { 67, 53, "67x53 rgba8 d24s8 llvmpipe" },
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
        if (gls_bind(&e, proc, NULL)) {
            printf("gl-ref: FAIL every entry the scenes call\n");
            fails++;
        }
        gls_bind_ext(&e, proc, NULL);
        e.w = k->w;
        e.h = k->h;
        e.config = k->name;
        e.print = print;
        e.clamp_spec = 1;               /* Mesa: GL_CLAMP to the letter */
        e.dxt_card = 0;                 /* Mesa: the appendix's arithmetic, its thirds truncated */
        gls_run(&e, (const char *const *)(argv + 1), (unsigned)(argc - 1));
        checks += e.checks;
        fails += e.fails;
        make_current(dpy, NULL, NULL, NULL);
        destroy_surface(dpy, surf);
        destroy_context(dpy, ctx);
    }
    fails -= nknown;
    printf("gl-ref: done: %u failure(s) of %u checks (%u known differences of Mesa)\n", fails, checks, nknown);
    return fails ? 1 : 0;
}
