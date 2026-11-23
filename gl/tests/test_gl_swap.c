/* SPDX-License-Identifier: MIT */
/* test_gl_swap.c - the present path's parts in gl/ on the host (plan 4.5,
 * 4.6; steps G6 and G7): glDrawBuffer(GL_FRONT) hands the drawable to the
 * shell at glFlush and glFinish, once for each picture; WGL_EXT_swap_control's
 * interval per drawable; gl_drv_finish. */
#include "gltest.h"

static u32 fronts, front_presents;
static struct gl_drawable *front_dr;
static struct gl_bo screen;
static int show;                        /* the hook copies (a window in the foreground) or drops the frame */

static void front(void *ctx, struct gl_drawable *dr)
{
    struct gl_present pr;
    struct gl_rect r;
    u32 seq;
    (void)ctx;
    fronts++;
    front_dr = dr;
    if (!show) return;
    r.x0 = r.y0 = 0;
    r.x1 = 16;
    r.y1 = 8;
    pr.dst = screen.gpu;
    pr.pitch = 64;
    pr.width = 16;
    pr.height = 8;
    pr.color = GL_DRV_COLOR_BGRA8;
    pr.dx = pr.dy = 0;
    pr.nrect = 1;
    pr.rect = &r;
    if (gl_drv_present(dr, &pr, &seq) == 0) front_presents++;
}

static u32 px(u32 x, u32 y)
{
    const unsigned char *p = (const unsigned char *)screen.cpu + y * 64 + x * 4;
    return (u32)p[2] << 16 | (u32)p[1] << 8 | p[0];
}

static void clear(GLfloat r, GLfloat g, GLfloat b)
{
    G(ClearColor)(r, g, b, 1.0f);
    G(Clear)(GL_COLOR_BUFFER_BIT);
}

int main(void)
{
    struct gl_drawable_desc d;
    struct gl_drawable *d2;
    u32 kicks;
    fake_init(&F);
    F.os.front = front;
    CHECK(gl_drv_open(&F.os) == 0);
    d.width = 16;
    d.height = 8;
    d.color = GL_DRV_COLOR_BGRA8;
    d.depth_bits = 24;
    d.stencil_bits = 8;
    d.samples = 0;
    CHECK((C = gl_drv_context_create()) != NULL && (D = gl_drv_drawable_create(&d)) != NULL);
    CHECK(gl_drv_make_current(C, D) == 0);
    CHECK(F.os.bo_alloc(F.os.ctx, 64 * 8, 0, GL_BO_CPU, &screen) == 0);
    memset(screen.cpu, 0, 64 * 8);
    show = 1;

    /* the back buffer is the draw buffer: glFlush and glFinish show nothing */
    clear(1, 0, 0);
    G(Flush)();
    G(Finish)();
    CHECK(fronts == 0 && px(3, 3) == 0);

    /* the front buffer: glFlush shows the picture, once */
    G(DrawBuffer)(GL_FRONT);
    clear(0, 1, 0);
    G(Flush)();
    CHECK(fronts == 1 && front_dr == D && front_presents == 1);
    CHECKF(px(3, 3) == 0x00ff00, "after glFlush: %06x", px(3, 3));
    kicks = F.kicks;
    G(Flush)();
    G(Flush)();
    G(Finish)();
    CHECKF(fronts == 1 && F.kicks == kicks, "nothing new: %u presents, %u kicks more", fronts, F.kicks - kicks);
    /* glFinish too, and the other names of the front buffer */
    clear(0, 0, 1);
    G(Finish)();
    CHECK(fronts == 2 && px(15, 7) == 0x0000ff);
    G(DrawBuffer)(GL_FRONT_AND_BACK);
    clear(1, 1, 0);
    G(Flush)();
    CHECK(fronts == 3 && px(0, 0) == 0xffff00);
    G(DrawBuffer)(GL_FRONT_LEFT);
    clear(1, 0, 1);
    G(Flush)();
    CHECK(fronts == 4 && px(0, 0) == 0xff00ff);
    /* a shell that drops the frame (the display is not Windows'): the
     * drawing is kicked all the same and not offered again */
    show = 0;
    clear(1, 1, 1);
    kicks = F.kicks;
    G(Flush)();
    CHECK(fronts == 5 && F.kicks == kicks + 1 && px(0, 0) == 0xff00ff);
    G(Flush)();
    CHECK(fronts == 5 && F.kicks == kicks + 1);
    show = 1;
    /* back to the back buffer */
    G(DrawBuffer)(GL_BACK);
    clear(0, 0, 0);
    G(Flush)();
    G(Finish)();
    CHECK(fronts == 5 && px(0, 0) == 0xff00ff);
    CHECK(G(GetError)() == GL_NO_ERROR);

    /* the swap interval: per drawable, 1 at creation, through the current
     * context */
    CHECK(gl_drv_swap_interval(D) == 1 && gl_wglGetSwapIntervalEXT() == 1);
    CHECK(gl_wglSwapIntervalEXT(0) == 1 && gl_drv_swap_interval(D) == 0 && gl_wglGetSwapIntervalEXT() == 0);
    CHECK(gl_wglSwapIntervalEXT(4) == 1 && gl_drv_swap_interval(D) == 4);
    CHECK(gl_wglSwapIntervalEXT(-1) == 0 && gl_drv_swap_interval(D) == 4);
    CHECK((d2 = gl_drv_drawable_create(&d)) != NULL);
    CHECK(gl_drv_swap_interval(d2) == 1);
    gl_drv_set_swap_interval(d2, 2);
    CHECK(gl_drv_make_current(C, d2) == 0 && gl_wglGetSwapIntervalEXT() == 2);
    CHECK(gl_drv_make_current(C, D) == 0 && gl_wglGetSwapIntervalEXT() == 4);
    CHECK(gl_drv_make_current(NULL, NULL) == 0);
    CHECK(gl_wglSwapIntervalEXT(1) == 0 && gl_wglGetSwapIntervalEXT() == 0);    /* no current context */
    /* the functions by name only as caps.c reports the extension */
    {
        int named = gl_caps_has_ext("WGL_EXT_swap_control");
        CHECK((gl_drv_get_proc("wglSwapIntervalEXT") == (gl_proc)gl_wglSwapIntervalEXT) == named);
        CHECK((gl_drv_get_proc("wglGetSwapIntervalEXT") == (gl_proc)gl_wglGetSwapIntervalEXT) == named);
        CHECK((gl_drv_get_proc("wglSwapIntervalEXT") != NULL) == named);
    }

    /* gl_drv_finish: everything kicked and waited for */
    CHECK(gl_drv_make_current(C, D) == 0);
    clear(1, 0, 0);
    kicks = F.kicks;
    CHECK(gl_drv_finish() == 0 && F.kicks == kicks + 1);

    CHECK(F.bad_headers == 0);
    gl_drv_make_current(NULL, NULL);
    gl_drv_drawable_destroy(d2);
    F.os.bo_free(F.os.ctx, &screen);
    teardown();
    return done("test_gl_swap");
}
