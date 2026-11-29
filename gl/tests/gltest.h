/* SPDX-License-Identifier: MIT */
/*
 * gltest.h - shared by gl/'s host tests: a check macro and a context over
 * the fake OS layer (fake.h) with a current drawable.
 */
#ifndef NV50_GL_GLTEST_H
#define NV50_GL_GLTEST_H

#include "gl_int.h"
#include "fake.h"
#include "nv50_classes.h"
#include "hw/nv50_3d.h"
#include "hw/nv50_2d.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
#define CHECKF(c, ...) do { checks++; if (!(c)) { fails++; fprintf(stderr, "FAIL %s:%d: %s: ", __FILE__, __LINE__, #c); \
                                                   fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)

/* an entry of the dispatch table, as OPENGL32.DLL would call it */
#define G(name) ((gl_pfn_##name)gl_entry_table[GL_E_##name])

static struct fake F;
static struct gl_context *C;
static struct gl_drawable *D;
static u32 setup_opts;              /* gl_os.options of the next setup (GL_OPT_*) */
static u32 setup_fsaa;              /* gl_os.fsaa's answer for the next setup (G11) */
static u64 setup_vram;              /* gl_os.vram_free's answer for the next setup; 0: unknown */
static u32 setup_fail_kind;         /* bo_alloc of this kind fails in the next setup (fake.h fail_kind) */
static u32 setup_fail_flags;        /* bo_alloc with these GL_BO_* flags fails in the next setup (fake.h fail_flags) */
static u32 setup_samples;           /* the drawable's desc.samples (a pixel format's; docs/history/plans/msaa-plan.md WP2) */
static u32 setup_units;             /* gl_os.tex_units of the next setup (gl32's GlTexUnits; 0: none) */

static __inline int setup(u32 w, u32 h, u32 color, u32 depth, u32 stencil)
{
    struct gl_drawable_desc d;
    fake_init(&F);
    F.os.options = setup_opts;
    F.os.tex_units = setup_units;
    F.fsaa = setup_fsaa;
    F.vram_free = setup_vram;
    F.fail_kind = setup_fail_kind;
    F.fail_flags = setup_fail_flags;
    if (getenv("GL_TEST_ECHO")) F.echo = 1;
    if (gl_drv_open(&F.os)) return 1;
    d.width = w;
    d.height = h;
    d.color = color;
    d.depth_bits = depth;
    d.stencil_bits = stencil;
    d.samples = setup_samples;
    if (!(C = gl_drv_context_create()) || !(D = gl_drv_drawable_create(&d))) return 1;
    return gl_drv_make_current(C, D);
}

static __inline void teardown(void)
{
    gl_drv_make_current(NULL, NULL);
    gl_drv_drawable_destroy(D);
    gl_drv_context_destroy(C);
    gl_drv_close();
    fake_fini(&F);
    C = NULL;
    D = NULL;
}

static __inline int done(const char *name)
{
    if (fails) {
        printf("%s: %d of %d checks FAILED\n", name, fails, checks);
        return 1;
    }
    printf("%s: %d checks ok\n", name, checks);
    return 0;
}

#endif
