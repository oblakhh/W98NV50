/* SPDX-License-Identifier: MIT */
/* test_gl_table.c - the generated dispatch table (gl/gen/gl_entries.c)
 * against its committed input (gl/gen/gl11.in, GLDISPATCHTABLE's order),
 * the stubs' error and log line, caps.c's strings and extension lookup. */
#include "gltest.h"

int main(void)
{
    FILE *f = fopen("gl/gen/gl11.in", "r");
    char line[512];
    u32 n = 0, i, j, impl = 0, count = 0;
    const gl_proc *t;
    CHECK(f != NULL);
    while (f && fgets(line, sizeof line, f)) {
        char name[64];
        unsigned idx;
        if (line[0] == '#') continue;
        if (sscanf(line, "%u\t%63s", &idx, name) != 2) continue;
        CHECKF(idx == n, "line %u index %u", n, idx);
        if (idx < GL_E_COUNT) CHECKF(!strcmp(gl_entry_names[idx] + 2, name), "%u: %s / %s", idx, gl_entry_names[idx], name);
        n++;
    }
    if (f) fclose(f);
    CHECK(n == 336 && GL_E_COUNT == 336);
    /* gldrv.h's positions of a few the games call (OPENGL_VERSION_110_ENTRIES) */
    CHECK(GL_E_NewList == 0 && GL_E_Begin == 7 && GL_E_Vertex3f == 136 && GL_E_Clear == 203);
    CHECK(GL_E_ReadPixels == 256 && GL_E_GetString == 275 && GL_E_BindTexture == 307 && GL_E_PushClientAttrib == 335);
    t = gl_drv_table(&count);
    CHECK(t == gl_entry_table && count == 336);
    for (i = 0; i < GL_E_COUNT; i++) {
        CHECKF(t[i] != NULL, "entry %u", i);
        impl += gl_entry_implemented[i];
        for (j = 0; j < i; j += 7) CHECKF(t[j] != t[i] || i == j, "entries %u and %u share a function", i, j);
    }
    printf("test_gl_table: %u of 336 entries have a gli_ function or derive from one\n", impl);
    CHECK(gl_entry_implemented[GL_E_Clear] && gl_entry_implemented[GL_E_Color3ub] && gl_entry_implemented[GL_E_Vertex2d]);
    CHECK(gl_entry_implemented[GL_E_Lightfv] && gl_entry_implemented[GL_E_Materialfv]);   /* G21 */
    /* since docs/history/plans/gl11-plan.md WP0 every entry has a gli_ function or
     * derives from one; those not implemented yet are skeletons that
     * behave as the generated stubs did */
    CHECK(impl == 336 && gl_entry_implemented[GL_E_LineStipple] && gl_entry_implemented[GL_E_RasterPos2i]);
    /* a stub: GL_INVALID_OPERATION, its name once in the log. No entry is
     * one since docs/history/plans/gl11-plan.md WP7 (glPassThrough was the last
     * skeleton); util.c's gl_stub_hit is kept and behaves so */
    CHECK(setup(16, 16, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    {
        u32 lines = F.lines;
        gl_stub_hit(GL_E_PassThrough);
        CHECK(G(GetError)() == GL_INVALID_OPERATION);
        CHECK(F.lines == lines + 1 && strstr(F.last_line, "gl: glPassThrough not implemented") != NULL);
        gl_stub_hit(GL_E_PassThrough);
        CHECK(F.lines == lines + 1);    /* once per entry and process */
        CHECK(G(GetError)() == GL_INVALID_OPERATION);
        CHECK(G(GetError)() == GL_NO_ERROR);
        lines = F.lines;
        G(PassThrough)(1.0f);           /* the entries themselves: ignored outside their modes (5.2, 5.3) */
        G(InitNames)();
        CHECK(G(GetError)() == GL_NO_ERROR && F.lines == lines);
        /* a derived entry converts to its canonical one: glEdgeFlagv to
         * glEdgeFlag (was a skeleton's example until WP5; no skeleton with
         * derived forms is left) */
        lines = F.lines;
        {
            GLboolean flag = GL_FALSE;
            GLint v = -1;
            G(EdgeFlagv)(&flag);
            G(GetIntegerv)(GL_EDGE_FLAG, &v);
            CHECK(G(GetError)() == GL_NO_ERROR && v == GL_FALSE && F.lines == lines);
            G(EdgeFlag)(GL_TRUE);
        }
    }
    /* a GL error is loud (4.8): the first of each entry and process is in
     * the log with the entry's name, an enumerated argument with its values */
    {
        u32 lines = F.lines;
        G(Scissor)(0, 0, -1, -1);
        CHECK(G(GetError)() == GL_INVALID_VALUE);
        CHECK(F.lines == lines + 1 && strstr(F.last_line, "gl: glScissor: GL error 501 (GL_INVALID_VALUE)") != NULL);
        G(Scissor)(0, 0, -1, -1);
        CHECK(G(GetError)() == GL_INVALID_VALUE && F.lines == lines + 1);
        G(TexParameteri)(GL_TEXTURE_2D, 0x1234, 7);
        CHECK(G(GetError)() == GL_INVALID_ENUM);
        CHECK(F.lines == lines + 2 &&
              strstr(F.last_line, "gl: glTexParameteri: GL error 500 (GL_INVALID_ENUM) for 1234, 7") != NULL);
        G(TexParameteri)(GL_TEXTURE_2D, 0x1234, 8);
        CHECK(G(GetError)() == GL_INVALID_ENUM && F.lines == lines + 2);
    }
    /* a refused value or state is named too: the arguments the rule
     * refused, the stack and its depth, a call between glBegin and glEnd
     * (what the demos' first runs logged without: docs/software.md) */
    {
        u32 lines = F.lines;
        ((gl_pfn_LockArraysEXT)gl_ext_table[GL_X_LockArraysEXT])(0, 0);
        CHECK(G(GetError)() == GL_INVALID_VALUE);
        CHECK(F.lines == lines + 1 &&
              strstr(F.last_line, "gl: glLockArraysEXT: GL error 501 (GL_INVALID_VALUE): first 0, count 0;") != NULL);
        ((gl_pfn_UnlockArraysEXT)gl_ext_table[GL_X_UnlockArraysEXT])();
        CHECK(G(GetError)() == GL_INVALID_OPERATION);
        CHECK(F.lines == lines + 2 && strstr(F.last_line, "(GL_INVALID_OPERATION): no lock held;") != NULL);
        G(Ortho)(0.0, 640.0, 0.0, 480.0, -0.25, -0.25);
        CHECK(G(GetError)() == GL_INVALID_VALUE);
        CHECK(F.lines == lines + 3 &&
              strstr(F.last_line, "gl: glOrtho: GL error 501 (GL_INVALID_VALUE): l 0.000, r 640.000, b 0.000, "
                                  "t 480.000, n -0.250, f -0.250;") != NULL);
        G(MatrixMode)(GL_PROJECTION);
        G(PopMatrix)();
        CHECK(G(GetError)() == GL_STACK_UNDERFLOW);
        CHECK(F.lines == lines + 4 && strstr(F.last_line, "(GL_STACK_UNDERFLOW): matrix mode 1701, depth 1;") != NULL);
        G(PushMatrix)();
        G(PushMatrix)();
        CHECK(G(GetError)() == GL_STACK_OVERFLOW);
        CHECK(F.lines == lines + 5 && strstr(F.last_line, "(GL_STACK_OVERFLOW): matrix mode 1701, depth 2;") != NULL);
        G(PopMatrix)();
        G(MatrixMode)(GL_MODELVIEW);
        G(Begin)(GL_QUADS);
        G(Rotatef)(-45.0f, 0.0f, 1.0f, 0.0f);
        G(End)();
        CHECK(G(GetError)() == GL_INVALID_OPERATION);
        CHECK(F.lines == lines + 6 &&
              strstr(F.last_line, "gl: glRotatef: GL error 502 (GL_INVALID_OPERATION): between glBegin and glEnd;") != NULL);
    }
    /* rule 1: the string names exactly what caps.c reports (no option set:
     * pending rows are not), under 1024 bytes (docs/history/plans/s3tc-plan.md D4) */
    {
        static const char *const known[] = { "WGL_EXT_swap_control", "GL_ARB_multitexture",
                                              "GL_EXT_compiled_vertex_array",
                                              "GL_EXT_texture_env_add", "GL_EXT_bgra", "GL_EXT_draw_range_elements",
                                              "GL_NV_fog_distance", "GL_EXT_texture_filter_anisotropic",
                                              "GL_EXT_texture_env_combine", "GL_ARB_texture_env_combine",
                                              "GL_NV_texture_env_combine4", "GL_EXT_texture_lod_bias", "GL_SGIS_texture_lod",
                                              "GL_EXT_texture_edge_clamp", "GL_ARB_texture_cube_map", "GL_EXT_rescale_normal",
                                              "GL_EXT_texture3D", "GL_EXT_separate_specular_color",
                                              "GL_ARB_texture_env_dot3", "GL_ARB_texture_border_clamp",
                                              "GL_ARB_texture_compression", "GL_EXT_texture_compression_s3tc",
                                              "GL_S3_s3tc", "GL_ARB_multisample",
                                              /* GL 1.4's twenty (docs/history/plans/gl14-plan.md 2) */
                                              "GL_EXT_blend_color", "GL_EXT_blend_minmax", "GL_EXT_blend_subtract",
                                              "GL_EXT_blend_func_separate", "GL_NV_blend_square", "GL_EXT_stencil_wrap",
                                              "GL_ARB_window_pos", "GL_EXT_multi_draw_arrays",
                                              "GL_ARB_texture_mirrored_repeat", "GL_IBM_texture_mirrored_repeat",
                                              "GL_ARB_texture_env_crossbar", "GL_ARB_point_parameters",
                                              "GL_EXT_point_parameters", "GL_EXT_secondary_color", "GL_EXT_fog_coord",
                                              "GL_SGIS_generate_mipmap", "GL_ARB_depth_texture", "GL_ARB_shadow",
                                              "GL_SGIX_depth_texture", "GL_SGIX_shadow" };
        const char *x = (const char *)G(GetString)(GL_EXTENSIONS);
        u32 k, len = (u32)strlen(x), named = 0;
        CHECK(len < 1024 && (len == 0 || x[len - 1] == ' '));
        for (k = 0; k < sizeof known / sizeof known[0]; k++) {
            char word[64];
            sprintf(word, "%s ", known[k]);
            CHECKF((strstr(x, word) != NULL) == (gl_caps_has_ext(known[k]) != 0), "%s", known[k]);
            named += strstr(x, word) != NULL;
        }
        for (k = 0, i = 0; k < len; k++) i += x[k] == ' ';
        CHECKF(i == named, "%u names, %u of them known here", i, named);
    }
    /* GL 1.4's twenty rows (docs/history/plans/gl14-plan.md 2, WP0): pending, in
     * force under GL_OPT_EXT_TEST and never in GL_EXTENSIONS before their
     * commit; the string with every one of them reported (in caps.c's
     * order, after the rows of today) stays below 1024 bytes (the plan's
     * 1015); the gates of 1.4's features follow the rows and the version */
    {
        static const char *const r14[20] = {
            "GL_EXT_blend_color", "GL_EXT_blend_minmax", "GL_EXT_blend_subtract", "GL_EXT_blend_func_separate",
            "GL_NV_blend_square", "GL_EXT_stencil_wrap", "GL_ARB_window_pos", "GL_EXT_multi_draw_arrays",
            "GL_ARB_texture_mirrored_repeat", "GL_IBM_texture_mirrored_repeat", "GL_ARB_texture_env_crossbar",
            "GL_ARB_point_parameters", "GL_EXT_point_parameters", "GL_EXT_secondary_color", "GL_EXT_fog_coord",
            "GL_SGIS_generate_mipmap", "GL_ARB_depth_texture", "GL_ARB_shadow", "GL_SGIX_depth_texture",
            "GL_SGIX_shadow" };
        const char *x = (const char *)G(GetString)(GL_EXTENSIONS);
        u32 k, opt, len = (u32)strlen(x), more = 0, reported = 0;
        for (k = 0; k < 20; k++) {
            char word[64];
            sprintf(word, "%s ", r14[k]);
            if (strstr(x, word)) reported++;
            else more += (u32)strlen(word);
        }
        printf("test_gl_table: GL_EXTENSIONS %u bytes, %u with GL 1.4's rows (%u of 20 reported)\n", len, len + more,
               reported);
        CHECKF(len + more < 1024, "GL_EXTENSIONS with GL 1.4's rows: %u bytes", len + more);
        CHECK(reported == 20 || len + more == 1015);
        for (opt = 0; opt < 2; opt++) {
            int on;
            if (opt) gl_scr.options |= GL_OPT_EXT_TEST;
            for (k = 0; k < 20; k++) {
                char word[64];
                sprintf(word, "%s ", r14[k]);
                CHECKF(gl_caps_has_ext(r14[k]) == (opt || strstr(x, word) != NULL), "%s in force (option %u)", r14[k],
                       opt);
            }
            CHECK(!strcmp((const char *)G(GetString)(GL_EXTENSIONS), x));
            /* each gate: its rows or version 14 (D15); GL_SGIX_shadow's by its row */
#define R(n) gl_caps_has_ext(r14[n])
            on = gl_caps_core(14);
            CHECKF(gl_has_blend_color() == (R(0) || on) && gl_has_blend_minmax() == (R(1) || on) &&
                   gl_has_blend_subtract() == (R(2) || on) && gl_has_blend_fsep() == (R(3) || on) &&
                   gl_has_blend_square() == (R(4) || on) && gl_has_stencil_wrap() == (R(5) || on) &&
                   gl_has_window_pos() == (R(6) || on) && gl_has_multidraw() == (R(7) || on) &&
                   gl_has_mirror() == (R(8) || R(9) || on) && gl_has_crossbar() == (R(10) || on) &&
                   gl_has_point_param() == (R(11) || R(12) || on) && gl_has_scolor() == (R(13) || on) &&
                   gl_has_fogcoord() == (R(14) || on) && gl_has_genmip() == (R(15) || on) &&
                   gl_has_depth_tex() == (R(16) || R(18) || on) && gl_has_shadow() == (R(17) || on) &&
                   gl_has_sgix_shadow() == R(19), "GL 1.4's gates (option %u)", opt);
            CHECK((gl_drv_get_proc("glBlendColorEXT") != NULL) == R(0) &&
                  (gl_drv_get_proc("glWindowPos2iARB") != NULL) == R(6) &&
                  (gl_drv_get_proc("glBlendEquationEXT") != NULL) == (R(1) || R(2)) &&
                  (gl_drv_get_proc("glBlendColor") != NULL) == on);
            /* no row reported and 1.3 in force: none of 1.4 without the option */
            if (!opt && !reported && !on) CHECK(!gl_has_blend_color() && !gl_has_scolor() && !gl_has_depth_tex());
            if (opt) CHECK(gl_has_blend_color() && gl_has_scolor() && gl_has_depth_tex() && gl_has_sgix_shadow());
#undef R
        }
        gl_scr.options &= ~GL_OPT_EXT_TEST;
        CHECK(gl_has_lod_bias());       /* GL_EXT_texture_lod_bias, reported */
    }
    /* the extension entries of glext.in: all there, handed out exactly
     * while their extension is reported (pending: test_gl_arrays, under
     * GL_OPT_EXT_TEST) */
    /* 38, GL 1.2 and 1.3's 51, GL_ARB_texture_compression's 7, GL_ARB_multisample's 1, GL 1.4's 47
     * core entries and their extensions' 47 names, GL_EXT_paletted_texture's 5 */
    CHECK(GL_X_COUNT == 196 && gl_ext_names[GL_X_COUNT] == NULL);
    for (i = 0; i < GL_X_COUNT; i++) {
        CHECKF(gl_ext_table[i] != NULL && !strncmp(gl_ext_names[i], "gl", 2), "extension entry %u", i);
        CHECKF((gl_drv_get_proc(gl_ext_names[i]) == gl_ext_table[i]) == (gl_caps_has_ext(gl_ext_exts[i]) != 0) &&
               (gl_drv_get_proc(gl_ext_names[i]) == NULL) == !gl_caps_has_ext(gl_ext_exts[i]),
               "%s: handed out or not as caps.c says", gl_ext_names[i]);
        for (j = 0; j < i; j++) CHECK(gl_ext_table[j] != gl_ext_table[i]);
    }
    /* a column of names joined by '|': any of them (glDrawRangeElements is
     * GL 1.2's name and GL_EXT_draw_range_elements'; its EXT name only the
     * extension's) */
    CHECK(!strcmp(gl_ext_exts[GL_X_DrawRangeElements], "GL_EXT_draw_range_elements|GL_VERSION_1_2") &&
          !strcmp(gl_ext_exts[GL_X_DrawRangeElementsEXT], "GL_EXT_draw_range_elements"));
    CHECK(gl_caps_has_ext("GL_X_none|GL_VERSION_1_2") == gl_caps_core(12) &&
          gl_caps_has_ext("GL_X_none|GL_VERSION_1_3") == gl_caps_core(13) &&
          gl_caps_has_ext("GL_VERSION_1_3|GL_EXT_bgra") && gl_caps_has_ext("GL_EXT_bgra|GL_X_none") &&
          !gl_caps_has_ext("GL_X_none|GL_Y_none"));
    gl_scr.options |= GL_OPT_EXT_TEST;
    CHECK(gl_caps_has_ext("GL_X_none|GL_VERSION_1_2") == gl_caps_core(12));
    gl_scr.options &= ~GL_OPT_EXT_TEST;
    /* WGL_EXT_swap_control (G7): reported, its functions from its row */
    CHECK(strstr((const char *)G(GetString)(GL_EXTENSIONS), "WGL_EXT_swap_control ") != NULL);
    CHECK(gl_drv_get_proc("wglSwapIntervalEXT") != NULL && gl_drv_get_proc("wglGetSwapIntervalEXT") != NULL);
    /* GL_ARB_multisample's entry: glSampleCoverageARB is glSampleCoverage
     * (glext.in), handed out by its row */
    CHECK(!strcmp(gl_ext_exts[GL_X_SampleCoverageARB], "GL_ARB_multisample") &&
          (gl_drv_get_proc("glSampleCoverageARB") != NULL) == (gl_caps_has_ext("GL_ARB_multisample") != 0));
    gl_scr.options |= GL_OPT_EXT_TEST;
    CHECK(gl_drv_get_proc("glSampleCoverageARB") == gl_ext_table[GL_X_SampleCoverageARB]);
    ((gl_pfn_SampleCoverageARB)gl_ext_table[GL_X_SampleCoverageARB])(0.25f, GL_TRUE);
    {
        GLfloat v = -1.0f;
        GLboolean b = GL_FALSE;
        G(GetFloatv)(GL_SAMPLE_COVERAGE_VALUE, &v);
        G(GetBooleanv)(GL_SAMPLE_COVERAGE_INVERT, &b);
        CHECKF(v == 0.25f && b == GL_TRUE && G(GetError)() == GL_NO_ERROR, "glSampleCoverageARB: %g %u", v, b);
    }
    gl_scr.options &= ~GL_OPT_EXT_TEST;
    /* The WGL string (docs/history/plans/msaa-plan.md 3.3): the reported rows that
     * name it (WGL_EXT_swap_control in both strings, the WGL_ARB ones in it
     * alone), in byte order, one space between two names, none at the end;
     * the pending ones neither in it nor in GL_EXTENSIONS, also under
     * GL_OPT_EXT_TEST, where they are in force */
    {
        static const char *const wgl[] = { "WGL_ARB_extensions_string", "WGL_ARB_multisample", "WGL_ARB_pixel_format",
                                           "WGL_EXT_extensions_string", "WGL_EXT_swap_control" };
        char want[256];
        const char *x = (const char *)G(GetString)(GL_EXTENSIONS);
        int reported[5];
        u32 k, opt;
        for (k = 0; k < 5; k++) reported[k] = gl_caps_has_ext(wgl[k]);    /* no option set: the reported rows */
        CHECK(reported[4]);
        for (opt = 0; opt < 2; opt++) {
            if (opt) gl_scr.options |= GL_OPT_EXT_TEST;
            want[0] = 0;
            for (k = 0; k < 5; k++) {
                char word[64];
                sprintf(word, "%s ", wgl[k]);
                CHECKF((strstr(x, word) != NULL) == (k == 4), "%s in GL_EXTENSIONS: only WGL_EXT_swap_control", wgl[k]);
                CHECKF(gl_caps_has_ext(wgl[k]) == (reported[k] || opt), "%s in force (option %u)", wgl[k], opt);
                if (!reported[k]) continue;
                if (want[0]) strcat(want, " ");
                strcat(want, wgl[k]);
            }
            CHECKF(!strcmp(gl_caps_wgl_string(), want), "the WGL string \"%s\", want \"%s\"", gl_caps_wgl_string(), want);
            CHECK(!strcmp((const char *)G(GetString)(GL_EXTENSIONS), x));
        }
        gl_scr.options &= ~GL_OPT_EXT_TEST;
        /* all five: the plan's 113 bytes */
        CHECK(!(reported[0] && reported[1] && reported[2] && reported[3]) || strlen(gl_caps_wgl_string()) == 113);
        gl_scr.options |= GL_OPT_CORE_ONLY;
        CHECK(!strcmp(gl_caps_wgl_string(), ""));
        gl_scr.options &= ~GL_OPT_CORE_ONLY;
    }
    /* The pixel formats (docs/history/plans/msaa-plan.md 3.2): the three plain ones
     * of today (gl32 offers these, never counting the pending ones), the
     * nine with samples after them under GL_OPT_EXT_TEST, each the twin of
     * the plain format three by three before it */
    {
        static const u32 want[12][3] = { { 24, 8, 0 }, { 24, 0, 0 }, { 16, 0, 0 }, { 24, 8, 2 }, { 24, 0, 2 }, { 16, 0, 2 },
                                         { 24, 8, 4 }, { 24, 0, 4 }, { 16, 0, 4 }, { 24, 8, 8 }, { 24, 0, 8 }, { 16, 0, 8 } };
        u32 k, opt, n = gl_caps_pf_count();
        CHECKF(n == 3 || n == 12, "%u formats reported", n);
        for (opt = 0; opt < 2; opt++) {
            if (opt) {
                gl_scr.options |= GL_OPT_EXT_TEST;
                n = 12;
            }
            CHECK(gl_caps_pf_count() == n && gl_caps_pf(0) == NULL && gl_caps_pf(n + 1) == NULL);
            for (k = 1; k <= n; k++) {
                const struct gl_pf *f = gl_caps_pf(k), *twin = gl_caps_pf((k - 1) % 3 + 1);
                CHECKF(f && f->depth == want[k - 1][0] && f->stencil == want[k - 1][1] && f->samples == want[k - 1][2] &&
                       f->depth == twin->depth && f->stencil == twin->stencil && !strcmp(f->test, k <= 3 ? "pf" : "msaa"),
                       "format %u (option %u)", k, opt);
            }
        }
        gl_scr.options &= ~GL_OPT_EXT_TEST;
    }
    /* the version as a cap (docs/history/plans/gl13-plan.md 3.1): GL_VERSION names
     * GL_CORE_REPORTED; a version built but not reported is in force under
     * GL_OPT_EXT_TEST only, and its core entries (glext.in's
     * GL_VERSION_1_2/1_3 column) are handed out exactly then */
    {
        const char *v = (const char *)G(GetString)(GL_VERSION);
        int rep = !strncmp(v, "1.4.0 ", 6) ? 14 : !strncmp(v, "1.3.0 ", 6) ? 13 : !strncmp(v, "1.2.1 ", 6) ? 12 :
                  !strncmp(v, "1.1.0 ", 6) ? 11 : 0;
        int built;
        CHECKF(rep != 0, "GL_VERSION \"%s\"", v);
        CHECK(gl_drv_core() == rep && gl_caps_core(11) && !gl_caps_core((u32)rep + 1));
        CHECK(gl_caps_has_ext("GL_VERSION_1_2") == gl_caps_core(12) && gl_caps_has_ext("GL_VERSION_1_3") == gl_caps_core(13) &&
              gl_caps_has_ext("GL_VERSION_1_4") == gl_caps_core(14));
        CHECK((gl_drv_get_proc("glTexImage3D") != NULL) == (rep >= 12) &&
              (gl_drv_get_proc("glActiveTexture") != NULL) == (rep >= 13) &&
              (gl_drv_get_proc("glBlendColor") != NULL) == (rep >= 14) &&
              (gl_drv_get_proc("glWindowPos2iv") != NULL) == (rep >= 14));
        CHECK(strstr((const char *)G(GetString)(GL_EXTENSIONS), "GL_VERSION") == NULL);
        gl_scr.options |= GL_OPT_EXT_TEST;
        built = gl_drv_core();
        CHECK(built >= rep && gl_caps_core((u32)built) && !gl_caps_core((u32)built + 1));
        CHECK((gl_drv_get_proc("glTexImage3D") != NULL) == (built >= 12) &&
              (gl_drv_get_proc("glMultiTexCoord2f") != NULL) == (built >= 13) &&
              (gl_drv_get_proc("glSecondaryColor3ub") != NULL) == (built >= 14));
        CHECK(!strcmp((const char *)G(GetString)(GL_VERSION), v));
        gl_scr.options &= ~GL_OPT_EXT_TEST;
        printf("test_gl_table: GL %d.%d reported, %d.%d built\n", rep / 10, rep % 10, built / 10, built % 10);
    }
    /* a stub among the extension entries: the stub's error and its name
     * once in the log, as the program called it. No extension entry is
     * one since docs/history/plans/gl13-plan.md WP6 (the transposes, glSampleCoverage
     * and the compressed commands were the last skeletons); gl_stub_hit is
     * called as a skeleton would call it under the entry's number */
    {
        u32 lines = F.lines;
        static const GLdouble m[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
        gl_stub_hit(GL_E_COUNT + GL_X_LoadTransposeMatrixd);
        CHECK(G(GetError)() == GL_INVALID_OPERATION);
        CHECK(F.lines == lines + 1 && strstr(F.last_line, "gl: glLoadTransposeMatrixd not implemented") != NULL);
        gl_stub_hit(GL_E_COUNT + GL_X_LoadTransposeMatrixd);
        CHECK(G(GetError)() == GL_INVALID_OPERATION && F.lines == lines + 1);
        /* the entry itself: derived from the f form, no error, nothing logged */
        ((gl_pfn_LoadTransposeMatrixd)gl_ext_table[GL_X_LoadTransposeMatrixd])(m);
        CHECK(G(GetError)() == GL_NO_ERROR && F.lines == lines + 1);
    }
    /* GL 1.4's entries of the packages (docs/history/plans/gl14-plan.md 3.3), built:
     * WP5's derived ones (glFogCoordfEXT, glSecondaryColor3ubvEXT) set the
     * current values through glFogCoordf and glSecondaryColor3f (table 2.6:
     * c / 255, alpha 1), no error, nothing logged; WP1's glBlendColor keeps
     * its clamped colour; WP4's glPointParameteriv through its float copy
     * takes the attenuation while the point parameters are in force
     * (GL_INVALID_ENUM otherwise), nothing logged */
    {
        static const GLubyte ub[3] = { 1, 2, 255 };
        static const GLint iv[3] = { 2, 0, 1 };
        u32 lines = F.lines;
        ((gl_pfn_FogCoordfEXT)gl_ext_table[GL_X_FogCoordfEXT])(3.0f);
        CHECK(G(GetError)() == GL_NO_ERROR && F.lines == lines && C->fogcoord == 3.0f);
        ((gl_pfn_SecondaryColor3ubvEXT)gl_ext_table[GL_X_SecondaryColor3ubvEXT])(ub);
        CHECK(G(GetError)() == GL_NO_ERROR && F.lines == lines && C->scolor[0] == 1.0f / 255.0f &&
              C->scolor[1] == 2.0f / 255.0f && C->scolor[2] == 1.0f && C->scolor[3] == 1.0f);
        ((gl_pfn_FogCoordfEXT)gl_ext_table[GL_X_FogCoordfEXT])(0.0f);
        ((gl_pfn_SecondaryColor3fEXT)gl_ext_table[GL_X_SecondaryColor3fEXT])(0.0f, 0.0f, 0.0f);
        lines = F.lines;
        ((gl_pfn_PointParameteriv)gl_ext_table[GL_X_PointParameteriv])(GL_POINT_DISTANCE_ATTENUATION, iv);
        if (gl_has_point_param())
            CHECK(G(GetError)() == GL_NO_ERROR && F.lines == lines && C->st.point_atten[0] == 2.0f &&
                  C->st.point_atten[1] == 0.0f && C->st.point_atten[2] == 1.0f);
        else
            CHECK(G(GetError)() == GL_INVALID_ENUM && C->st.point_atten[0] == 1.0f);   /* gl_error logs it */
        lines = F.lines;
        ((gl_pfn_BlendColor)gl_ext_table[GL_X_BlendColor])(2.0f, 0.5f, 0.25f, -1.0f);
        CHECK(G(GetError)() == GL_NO_ERROR && F.lines == lines && C->st.blend_color[0] == 1.0f &&
              C->st.blend_color[1] == 0.5f && C->st.blend_color[2] == 0.25f && C->st.blend_color[3] == 0.0f);
    }
    CHECK(!strcmp((const char *)G(GetString)(GL_VENDOR), "W98NV50"));
    CHECK(!strcmp((const char *)G(GetString)(GL_RENDERER), "W98NV50 GeForce GTS 250 (NV92)"));
    /* the board by the shell's PCI ID (gl_os pci_id): 0 above, a VxD from before */
    gl_scr.os.pci_id = 0x061510deu;
    CHECK(!strcmp((const char *)G(GetString)(GL_RENDERER), "W98NV50 GeForce GTS 250 (NV92)"));
    gl_scr.os.pci_id = 0x061110deu;
    CHECK(!strcmp((const char *)G(GetString)(GL_RENDERER), "W98NV50 GeForce 8800 GT (NV92)"));
    /* a board not confirmed (core/board.c) has its own name, an ID the table
     * does not have the chip's */
    gl_scr.os.pci_id = 0x060110deu;
    CHECK(!strcmp((const char *)G(GetString)(GL_RENDERER), "W98NV50 GeForce 9800 GT (NV92)"));
    gl_scr.os.pci_id = 0x062010deu;
    CHECK(!strcmp((const char *)G(GetString)(GL_RENDERER), "W98NV50 NVIDIA G92 card 10DE:0620 (NV92)"));
    gl_scr.os.pci_id = 0;
    CHECK(G(GetString)(0x1234) == NULL && G(GetError)() == GL_INVALID_ENUM);
    /* no current context: entries do nothing */
    gl_drv_make_current(NULL, NULL);
    G(Clear)(GL_COLOR_BUFFER_BIT);
    CHECK(G(GetError)() == GL_NO_ERROR);
    gl_drv_make_current(C, D);
    teardown();
    return done("test_gl_table");
}
