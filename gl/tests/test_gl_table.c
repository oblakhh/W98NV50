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
    printf("test_gl_table: %u of 336 entries implemented or derived\n", impl);
    CHECK(gl_entry_implemented[GL_E_Clear] && gl_entry_implemented[GL_E_Color3ub] && gl_entry_implemented[GL_E_Vertex2d]);
    CHECK(!gl_entry_implemented[GL_E_Lightfv] && !gl_entry_implemented[GL_E_TexImage1D]);
    /* a stub: GL_INVALID_OPERATION, its name once in the log */
    CHECK(setup(16, 16, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    {
        GLfloat v[4] = { 0, 0, 0, 0 };
        u32 lines = F.lines;
        G(Lightfv)(GL_LIGHT0, 0x1200, v);
        CHECK(G(GetError)() == GL_INVALID_OPERATION);
        CHECK(F.lines == lines + 1 && strstr(F.last_line, "gl: glLightfv not implemented") != NULL);
        G(Lightfv)(GL_LIGHT0, 0x1200, v);
        CHECK(F.lines == lines + 1);    /* once per entry and process */
        CHECK(G(GetError)() == GL_INVALID_OPERATION);
        CHECK(G(GetError)() == GL_NO_ERROR);
        CHECK(G(GenLists)(1) == 0);
        CHECK(G(GetError)() == GL_INVALID_OPERATION);
    }
    /* rule 1: the extensions with a passing scene (caps.c), and only their functions */
    CHECK(strstr((const char *)G(GetString)(GL_EXTENSIONS), "WGL_EXT_swap_control ") != NULL);
    CHECK(strlen((const char *)G(GetString)(GL_EXTENSIONS)) < 256);
    CHECK(gl_drv_get_proc("wglSwapIntervalEXT") != NULL && gl_drv_get_proc("wglGetSwapIntervalEXT") != NULL);
    CHECK(gl_drv_get_proc("glLockArraysEXT") == NULL && gl_drv_get_proc("glActiveTextureARB") == NULL);
    CHECK(!strncmp((const char *)G(GetString)(GL_VERSION), "1.1.0 ", 6));
    CHECK(!strcmp((const char *)G(GetString)(GL_VENDOR), "nvlegacy"));
    CHECK(!strcmp((const char *)G(GetString)(GL_RENDERER), "nvlegacy GeForce GTS 250 (NV92)"));
    CHECK(G(GetString)(0x1234) == NULL && G(GetError)() == GL_INVALID_ENUM);
    /* no current context: entries do nothing */
    gl_drv_make_current(NULL, NULL);
    G(Clear)(GL_COLOR_BUFFER_BIT);
    CHECK(G(GetError)() == GL_NO_ERROR);
    gl_drv_make_current(C, D);
    teardown();
    return done("test_gl_table");
}
