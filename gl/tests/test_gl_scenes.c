/* SPDX-License-Identifier: MIT */
/* test_gl_scenes.c - the card's scenes (scenes.c) through gl/ on the host,
 * over the fake channel that only clears and copies: the scenes that
 * consist of clears and read-backs must pass here as on the card, every
 * scene must use the API without leaving a GL error, and everything sent
 * must decode. The pixel results of the drawing scenes mean nothing here
 * (the fake draws nothing) and are not judged (read/depth's clears are:
 * the fake clears depth and copies by M2MF, G9; the select and feedback
 * groups are: their results are the buffers, computed on the CPU; and
 * spec/state, state, the raster colour and feedback; core12/ranges and
 * core12/version, state; core13's state checks, cube-proxy and version;
 * tex13's dot3-errors and border-state; GL 1.4's blend14, swrap, wpos and
 * mdraw state, errors, selection and feedback; point14's state, errors,
 * groups and lists; scolor's and fogcoord's state, groups, lists, the
 * raster distance, glArrayElement's and glInterleavedArrays' state;
 * depthtex's and shadow's state, level parameters, proxies, refusals,
 * groups and lists; core14's version and get-all; tex4's units, state,
 * feedback and the stacks' queries). core12/version,
 * core13/version, core14/version and core14/get-all run once more with
 * every extension row off (GL_OPT_CORE_ONLY: the versions' features and
 * names taken by the version alone).
 * G8's scenes run with the
 * pending extensions' entries (GL_OPT_EXT_TEST), as gl-gpu runs them; the
 * scenes' models are checked on the host's Mesa by build/gl-ref. */
#include "gltest.h"
#include "scenes.h"

static u32 bad_lines, cleared_fail;
static const char *judged_here[] = { "basic/clear ", "basic/clear-scissor ", "read/depth scissored clears ", "select/",
                                     "feedback/", "spec/state ", "core12/ranges ", "core12/version ", "core13/version ",
                                     /* GL 1.3's state checks (the pictures not) */
                                     "core13/names gl", "core13/names GL_", "core13/names the 32", "core13/names each",
                                     "core13/names the selectors", "core13/names the two units by",
                                     "core13/transpose gl", "core13/transpose the transposes",
                                     "core13/transpose feedback", "core13/multisample-state the ",
                                     "core13/multisample-state gl", "core13/multisample-state GL_",
                                     "core13/multisample-state changed", "core13/multisample-state back",
                                     "core13/multisample-state kept", "core13/multisample-state compiled",
                                     "core13/compressed GL_", "core13/compressed gl", "core13/compressed the generic formats drawn",
                                     "core13/cube-proxy ",
                                     /* WP7's state scenes */
                                     "tex13/dot3-errors ", "tex13/border-state ",
                                     /* S3TC's (docs/history/plans/s3tc-plan.md WP2): bytes and decodes through the fake's
                                      * copies, the level parameters, proxies, errors (the pictures not) */
                                     "s3tc/texlevel ", "s3tc/getteximage ", "s3tc/proxy ", "s3tc/errors ",
                                     "s3tc/getcompressed RGB", "s3tc/getcompressed DXT", "s3tc/getcompressed glCompressed",
                                     "s3tc/subimage a", "s3tc/subimage beyond", "s3tc/subimage DXT3",
                                     "s3tc/subimage glCompressed", "s3tc/subimage the 2x2", "s3tc/list compiled",
                                     "s3tc/arb-names gl",
                                     /* WP3's: the encoded blocks read back and judged, the errors, the level
                                      * parameters (the pictures not) */
                                     "s3tc/encode RGB", "s3tc/encode DXT", "s3tc/encode-levels RGB",
                                     "s3tc/encode-levels DXT", "s3tc/encode-sub RGB", "s3tc/encode-sub DXT",
                                     "s3tc/encode-sub glTexSubImage2D", "s3tc/encode-sub a", "s3tc/encode-sub beyond",
                                     "s3tc/copytex RGB", "s3tc/copytex DXT", "s3tc/copytex glCopyTex",
                                     "s3tc/generic GL_COMPRESSED_RGB ", "s3tc/generic GL_COMPRESSED_RGBA ",
                                     "s3tc/generic GL_COMPRESSED_TEXTURE_FORMATS", "s3tc/generic the generic formats ",
                                     "s3tc/s3-names GL_RGB", "s3tc/replaced ",
                                     /* GL 1.4's WP1 (docs/history/plans/gl14-plan.md): the state, the queries, the
                                      * errors, selection and feedback (the pictures not) */
                                     "blend14/state ", "blend14/errors ", "blend14/attrib GL_", "blend14/list GL_",
                                     "blend14/list the list called", "swrap/state ", "wpos/xyz gl", "wpos/xyz the 16",
                                     "wpos/colors GL_", "wpos/texcoords GL_", "wpos/distance GL_", "wpos/bitmap gl",
                                     "wpos/select ", "wpos/list GL_", "wpos/list the list", "mdraw/errors glMulti",
                                     /* WP4's: the point parameters' state, queries, groups, lists and errors */
                                     "point14/state ", "point14/errors ", "point14/attrib GL_", "point14/list GL_",
                                     "point14/list the list called",
                                     /* WP5's: the secondary colour's and the fog coordinate's state, groups,
                                      * lists, the raster distance (the pictures not) */
                                     "scolor/state ", "scolor/attrib ", "scolor/list compiled", "scolor/list glCallList",
                                     "scolor/list glSecondaryColorPointer", "scolor/immediate glArrayElement",
                                     "scolor/interleaved glInterleavedArrays", "fogcoord/state ", "fogcoord/attrib ",
                                     "fogcoord/list compiled", "fogcoord/list glCallList", "fogcoord/rasterpos ",
                                     /* WP6's: every level read back through the fake's 2D engine (its bilinear
                                      * reduction by the card's rule) and the CPU's (the pictures not) */
                                     "genmip/state ", "genmip/2d GL_", "genmip/2d glTexImage2D", "genmip/1d ",
                                     "genmip/3d ", "genmip/cube ", "genmip/subimage ", "genmip/copy ",
                                     "genmip/base-level ", "genmip/npot-chain ", "genmip/s3tc ", "genmip/proxy ",
                                     "genmip/flag-off GL_", "genmip/flag-off glTex", "genmip/attrib ", "genmip/list ",
                                     /* WP7's: the depth textures' and the compare's state, level parameters,
                                      * proxies, refusals, groups and lists (the pictures not) */
                                     "depthtex/state ", "depthtex/level ", "depthtex/proxy ", "depthtex/getteximage ",
                                     "depthtex/errors ", "depthtex/attrib ", "depthtex/list glNewList",
                                     "depthtex/list glCallList", "shadow/state ", "shadow/sgix GL_TEXTURE_",
                                     /* WP8's: GL 1.4's state by its core names, its names answered */
                                     "core14/version ", "core14/get-all ",
                                     /* WP9's: the units, their state, feedback, the stacks (the pictures not) */
                                     "tex4/units ", "tex4/state ", "tex4/feedback ", "tex4/attrib glPop",
                                     "tex4/texmat GL_", "tex4/list the list compiled",
                                     "tex4/immediate glMultiTexCoord",
                                     /* paletted textures' (docs/history/plans/paletted.md S7, S8): the tables, the queries,
                                      * the errors, lists and the shared table's enable (the pictures not) */
                                     "paltex/get ", "paltex/errors ", "paltex/lists ", "shpal/state " };

static void print(void *ctx, const char *line)
{
    u32 i;
    (void)ctx;
    if (strstr(line, "left a GL error")) {
        bad_lines++;
        printf("  %s\n", line);
    }
    for (i = 0; i < sizeof judged_here / sizeof judged_here[0]; i++)
        if (!strncmp(line, "FAIL ", 5) && !strncmp(line + 5, judged_here[i], strlen(judged_here[i])) &&
            strncmp(line + 5, "feedback/render ", 16)) {     /* that one reads pixels */
            cleared_fail++;
            printf("  %s\n", line);
        }
    if (getenv("GL_TEST_ECHO")) printf("  %s\n", line);
}

static gl_proc proc(void *ctx, const char *name)
{
    u32 i;
    (void)ctx;
    for (i = 0; i < GL_E_COUNT; i++)
        if (!strcmp(gl_entry_names[i], name)) return gl_entry_table[i];
    return NULL;
}

/* the extension entries as DrvGetProcAddress gives them (pending ones
 * under GL_OPT_EXT_TEST) */
static gl_proc xproc(void *ctx, const char *name)
{
    (void)ctx;
    return gl_drv_get_proc(name);
}

int main(void)
{
    static const u32 sizes[2][2] = { { 64, 48 }, { 67, 53 } };
    static const u32 colors[2] = { GL_DRV_COLOR_BGRA8, GL_DRV_COLOR_B5G6R5 };
    u32 s, c;
    for (s = 0; s < 2; s++)
        for (c = 0; c < 2; c++) {
            struct gls e;
            memset(&e, 0, sizeof e);
            setup_opts = GL_OPT_EXT_TEST | GL_OPT_PAL;   /* G8's scenes run before their caps rows (caps.c pending) */
            CHECK(setup(sizes[s][0], sizes[s][1], colors[c], 24, colors[c] == GL_DRV_COLOR_BGRA8 ? 8 : 0) == 0);
            CHECK(gls_bind(&e, proc, NULL) == 0);
            CHECK(gls_bind_ext(&e, xproc, NULL) == 0);
            e.core = gl_drv_core();     /* the version built (GL_OPT_EXT_TEST), as gl-gpu runs it */
            e.dxt_card = 1;             /* the fake samples DXT as the card (dxtref.c) */
            e.w = (int)sizes[s][0];
            e.h = (int)sizes[s][1];
            e.config = "host";
            e.print = print;
    e.SwapIntervalEXT = (int (GLAPIENTRY *)(int))gl_drv_get_proc("wglSwapIntervalEXT");
    e.GetSwapIntervalEXT = (int (GLAPIENTRY *)(void))gl_drv_get_proc("wglGetSwapIntervalEXT");
            gls_run(&e, NULL, 0);
            CHECK(e.checks > 100);
            CHECK(F.bad_headers == 0);
            teardown();
        }
    /* the versions' features by the version alone (docs/history/plans/gl13-plan.md
     * WP8; docs/history/plans/gl14-plan.md WP8): every extension row off
     * (GL_OPT_CORE_ONLY), GL_EXTENSIONS empty, no extension entry given;
     * core12/version, core13/version, core14/version and core14/get-all
     * still pass (a version not built says "not offered") */
    {
        static const char *const only[4] = { "core12/version", "core13/version", "core14/version", "core14/get-all" };
        struct gls e;
        const GLubyte *x;
        memset(&e, 0, sizeof e);
        setup_opts = GL_OPT_EXT_TEST | GL_OPT_CORE_ONLY;
        CHECK(setup(64, 48, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
        x = G(GetString)(GL_EXTENSIONS);
        CHECK(x && !x[0]);
        CHECK(!gl_drv_get_proc("glActiveTextureARB") && !gl_drv_get_proc("wglSwapIntervalEXT"));
        CHECK(!gl_drv_get_proc("glActiveTexture") == (gl_drv_core() < 13));
        CHECK(!gl_drv_get_proc("glBlendColorEXT") && !gl_drv_get_proc("glWindowPos2fARB") &&
              !gl_drv_get_proc("glPointParameterfEXT") && !gl_drv_get_proc("glSecondaryColor3fEXT"));
        CHECK(!gl_drv_get_proc("glBlendColor") == (gl_drv_core() < 14));
        CHECK(!gl_drv_get_proc("glWindowPos3sv") == (gl_drv_core() < 14));
        CHECK(gls_bind(&e, proc, NULL) == 0);
        (void)gls_bind_ext(&e, xproc, NULL);    /* the extensions' entries are missing by design */
        e.core = gl_drv_core();
        e.w = 64;
        e.h = 48;
        e.config = "host, every extension row off";
        e.print = print;
        CHECK(gls_run(&e, only, 4) == 0);
        CHECK(e.checks >= (gl_drv_core() >= 14 ? 45u : gl_drv_core() >= 13 ? 20u : 10u));
        teardown();
        setup_opts = 0;
    }
    CHECK(bad_lines == 0);
    CHECK(cleared_fail == 0);
    return done("test_gl_scenes");
}
