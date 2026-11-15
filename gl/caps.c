/*
 * caps.c - what nv50gl reports, and the test that allows each row
 * (rule 1 for GL, docs/plans/opengl-plan.md section 6).
 *
 * A limit (glGet of GL_MAX_*, the point size and line width ranges, ...)
 * and an extension (GL_EXTENSIONS, gl_drv_get_proc) are reported only
 * when the scene this table names passes on the card (gl-gpu, make
 * hw-test) and, from G2 on, in the guest (gltest). The scene names are
 * group/name of gl/tests/scenes.c. GL 1.1's core is not a cap: what is not
 * implemented is a stub that logs (4.7) and the version stays "1.1.0".
 *
 * G1: no extension (G7: the first, WGL_EXT_swap_control); the limits below are the ones the basic, xform,
 * raster and read scenes check. G5: GL_MAX_TEXTURE_SIZE after tex/max-size
 * passed on the card and in the guest (2026-11-15).
 */
#include "gl_int.h"

#ifndef GL_BUILD_ID
#define GL_BUILD_ID "dev"
#endif

static const struct gl_limit limits[] = {
    { GL_MAX_MODELVIEW_STACK_DEPTH, 1, { 32.0f, 0.0f }, "xform/stacks" },
    { GL_MAX_PROJECTION_STACK_DEPTH, 1, { 2.0f, 0.0f }, "xform/stacks" },
    { GL_MAX_TEXTURE_STACK_DEPTH, 1, { 2.0f, 0.0f }, "xform/stacks" },
    { GL_MAX_VIEWPORT_DIMS, 2, { 8192.0f, 8192.0f }, "xform/viewport-max" },
    /* a 4096 x 4096 RGBA8 texture made, its corners and middle sampled;
     * 8192 refused (tex.c GL_TEX_MAX, the 13 levels of g3d_tex) */
    { GL_MAX_TEXTURE_SIZE, 1, { 4096.0f, 0.0f }, "tex/max-size" },
    /* points and lines of one pixel only: wider ones are G16's points scene */
    { GL_POINT_SIZE_RANGE, 2, { 1.0f, 1.0f }, "basic/points" },
    { GL_POINT_SIZE_GRANULARITY, 1, { 1.0f, 0.0f }, "basic/points" },
    { GL_LINE_WIDTH_RANGE, 2, { 1.0f, 1.0f }, "basic/lines" },
    { GL_LINE_WIDTH_GRANULARITY, 1, { 1.0f, 0.0f }, "basic/lines" },
    /* vertices 1/100 of a pixel on either side of a pixel centre land as
     * GL's rule says; GL 1.1's minimum is 4 bits */
    { GL_SUBPIXEL_BITS, 1, { 4.0f, 0.0f }, "basic/centres" },
};

const struct gl_limit *gl_caps_limit(GLenum pname)
{
    u32 i;
    for (i = 0; i < sizeof limits / sizeof limits[0]; i++)
        if (limits[i].pname == pname) return &limits[i];
    return NULL;
}

/* Extensions. A row is { name, the scene that allows it, its
 * functions }; the extension string is built from the rows (under 256
 * bytes, 4.7), and gl_caps_get_proc hands out only their functions. */
struct gl_ext_proc { const char *name; gl_proc proc; };
struct gl_ext { const char *name; const char *test; const struct gl_ext_proc *procs; };
static const struct gl_ext_proc swap_control_procs[] = {
    { "wglSwapIntervalEXT", (gl_proc)gl_wglSwapIntervalEXT },
    { "wglGetSwapIntervalEXT", (gl_proc)gl_wglGetSwapIntervalEXT },
    { NULL, NULL },
};
static const struct gl_ext exts[] = {
    /* the interval's state on the card and in the guest; what it does to
     * the swap in the guest: gltest swap's interval cases at 0, 1 and 2
     * (G7, 2026-11-15). In GL_EXTENSIONS, where Quake 2 and Quake III
     * look for it */
    { "WGL_EXT_swap_control", "swap/interval", swap_control_procs },
    { NULL, NULL, NULL },               /* ends with a NULL name */
};

static GLubyte ext_string[256];

const GLubyte *gl_caps_string(GLenum name)
{
    switch (name) {
    case GL_VENDOR: return (const GLubyte *)"nvlegacy";
    case GL_RENDERER: return (const GLubyte *)"nvlegacy GeForce GTS 250 (NV92)";
    case GL_VERSION: return (const GLubyte *)("1.1.0 " GL_BUILD_ID);
    case GL_EXTENSIONS: {
        u32 i, n = 0;
        for (i = 0; exts[i].name; i++) {
            const char *s = exts[i].name;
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

int gl_caps_has_ext(const char *name)
{
    u32 i;
    for (i = 0; exts[i].name; i++)
        if (same(exts[i].name, name)) return 1;
    return 0;
}

gl_proc gl_caps_get_proc(const char *name)
{
    u32 i, k;
    if (!name) return NULL;
    for (i = 0; exts[i].name; i++)
        for (k = 0; exts[i].procs && exts[i].procs[k].name; k++)
            if (same(exts[i].procs[k].name, name)) return exts[i].procs[k].proc;
    return NULL;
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
