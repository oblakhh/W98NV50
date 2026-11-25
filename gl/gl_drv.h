/* SPDX-License-Identifier: MIT */
/*
 * gl_drv.h - the narrow interface between the GL implementation (gl/) and
 * the shells that host it (docs/history/plans/opengl-plan.md 3, 4.1): gl32/
 * (the ICD, nv50gl.dll, G2) and tools/linux/gl-gpu (the card runner, G1).
 *
 * Everything Windows asks of an ICD stays on the shell's side; a Mesa port
 * would replace gl/ behind this header and keep the shell. gl/ itself is
 * portable C (GCC, MinGW), 32- and 64-bit clean, no OS header.
 *
 * One instance per process: gl_drv_open makes the channel and the 3D
 * context's fixed buffers (4.3), every context of the process draws on
 * that channel, and a context switch marks all state dirty. Contexts and
 * drawables are the shell's to pair: a drawable is what a window with a
 * pixel format is to GL (its back buffer, its depth/stencil buffer).
 */
#ifndef NV50_GL_DRV_H
#define NV50_GL_DRV_H

#include "glapi.h"
#include "gl_os.h"

struct gl_context;
struct gl_drawable;

/* the colour formats of a drawable (the desktop's, 4.3) */
#define GL_DRV_COLOR_BGRA8   1u     /* A8R8G8B8: 8 bits of alpha (32-bpp pixel formats) */
#define GL_DRV_COLOR_B5G6R5  2u     /* R5G6B5 (16-bpp pixel formats), no alpha */

struct gl_drawable_desc {
    u32 width, height;              /* pixels, 1..8192 */
    u32 color;                      /* GL_DRV_COLOR_* */
    u32 depth_bits;                 /* what the pixel format says (0, 16, 24); the buffer is Z32_FLOAT */
    u32 stencil_bits;               /* 0 or 8 */
    /* the samples a pixel the pixel format names (docs/history/plans/msaa-plan.md
     * 3.5, P-D3): 2, 4, 8: the drawable's buffers at that level (one level
     * lower at a time when they do not fit, P-D10), the tab's forced FSAA
     * not asked, GL sees them (GL_SAMPLE_BUFFERS, GL_MULTISAMPLE; WP2);
     * 0 (or 1), none: the driver tab's forced FSAA decides, invisible to
     * GL, as before */
    u32 samples;
};

/* The process's GL: the channel, the context buffers, the vertex ring.
 * 0, or non-zero (why in the log). gl_drv_close only once every context
 * and drawable is gone. */
int  gl_drv_open(const struct gl_os *os);
void gl_drv_close(void);

struct gl_context *gl_drv_context_create(void);        /* NULL: no memory, or not open */
void gl_drv_context_destroy(struct gl_context *c);      /* not while current */
/* wglShareLists(a, b): b uses a's texture objects from now on (and a b's,
 * should b share them further). 0, or non-zero: b has texture objects of
 * its own already (named ones; the default texture is each context's) */
int  gl_drv_share(struct gl_context *a, struct gl_context *b);
/* wglCopyContext(src, dst, mask): the attribute groups of mask (the
 * glPushAttrib bits) from src into dst (attrib.c, docs/history/plans/gl11-plan.md
 * WP2; WP8 wires DrvCopyContext to it): a push on src and a pop on dst,
 * texture bindings taken as names in dst's namespace. 0 (also for
 * src == dst), or non-zero: refused (a NULL context, or dst inside
 * glBegin) */
int  gl_drv_copy(struct gl_context *src, struct gl_context *dst, u32 mask);

struct gl_drawable *gl_drv_drawable_create(const struct gl_drawable_desc *d);
/* a new size (the window's client area): the buffers are made anew, their
 * contents undefined; 0, or non-zero (the old buffers stay) */
int  gl_drv_drawable_resize(struct gl_drawable *dr, u32 width, u32 height);
void gl_drv_drawable_destroy(struct gl_drawable *dr);   /* not while a current context draws into it */
/* the samples a pixel the drawable's buffers hold: 1, or the level they
 * were made at (2, 4, 8): its pixel format's (desc.samples) or the
 * driver's forced FSAA (G11: gl_os.fsaa), perhaps lowered to what fits.
 * The copies out (the swap, glReadPixels) resolve */
u32  gl_drv_drawable_samples(const struct gl_drawable *dr);
/* 1: those samples are the pixel format's and GL sees them
 * (GL_SAMPLE_BUFFERS 1); 0: one sample, or the forced FSAA below GL */
int  gl_drv_drawable_app_ms(const struct gl_drawable *dr);

/* c draws into dr from now on (both NULL: no current context). A context
 * made current for the first time gets its viewport and scissor box set to
 * the drawable's size (GL 1.1 2.10.1). 0, or non-zero. */
int  gl_drv_make_current(struct gl_context *c, struct gl_drawable *dr);
struct gl_context *gl_drv_current(void);

/* the GL 1.1 dispatch table: GL_E_COUNT (336) entries in GLDISPATCHTABLE
 * order (gl/gen/gl_entries.h), for DrvSetContext */
const gl_proc *gl_drv_table(u32 *count);
/* an extension function by name ("glLockArraysEXT"), only when gl/caps.c
 * reports its extension; NULL otherwise (DrvGetProcAddress). A core entry
 * beyond the table ("glActiveTexture") while its version is in force */
gl_proc gl_drv_get_proc(const char *name);
/* is gl/caps.c's row `name` in force (reported, or pending under
 * GL_OPT_EXT_TEST): the shell's own functions of a WGL row
 * (wglGetExtensionsStringARB, ...: gl32/wgl.c) are handed out by
 * DrvGetProcAddress only while it is (docs/history/plans/msaa-plan.md WP1; gl/pf.c).
 * Usable before gl_drv_open and after gl_drv_close */
int gl_drv_has_ext(const char *name);
/* the GL version in force: 11, 12, 13 or 14 (gl/caps.c gl_caps_core; under
 * GL_OPT_EXT_TEST the version built, else the one GL_VERSION names) */
int gl_drv_core(void);

/* The pixel formats gl/caps.c reports (rule 1; docs/history/plans/msaa-plan.md
 * 3.2): format i (1..gl_caps_pf_count()) is gl_caps_pf(i), NULL beyond.
 * The plain formats first, the ones with samples after them (P-D1), the
 * latter counted only under GL_OPT_EXT_TEST until they are reported. What
 * a format's descriptor says beyond these (the desktop's colour, the
 * flags) is the shell's. Usable before gl_drv_open and after gl_drv_close */
struct gl_pf {
    u32 depth, stencil;             /* bits: 24/8, 24/0, 16/0 */
    u32 samples;                    /* 0: none (WGL_SAMPLES_ARB 0), else 2, 4, 8 */
    const char *test;               /* the gltest case or scene group that allows the row */
};
u32 gl_caps_pf_count(void);
const struct gl_pf *gl_caps_pf(u32 i);
/* the WGL extension string (wglGetExtensionsStringARB/EXT; the plan's 3.3):
 * the reported rows of gl/caps.c that name it, in byte order, one space
 * between two names; "" when there is none */
const char *gl_caps_wgl_string(void);

/* Copies the drawable's back buffer to a pitch-linear surface (the
 * desktop for the swap, 4.6; any surface for the card tests): every
 * rectangle in drawable pixels (top-left origin, as stored), x0 < x1,
 * y0 < y1, lands at (dx + x, dy + y) of the destination, clipped to the
 * destination and to the drawable. The copy is queued on the channel
 * after the frame's drawing and kicked; *seq gets its fence. 0, or
 * non-zero (lost, or the formats differ). */
struct gl_rect { s32 x0, y0, x1, y1; };
struct gl_present {
    gpu_addr dst;                   /* the surface's first byte */
    u32 pitch;                      /* bytes, a multiple of 64 */
    u32 width, height;              /* the surface's size */
    u32 color;                      /* GL_DRV_COLOR_*: must be the drawable's */
    s32 dx, dy;                     /* where the drawable's (0, 0) lands */
    u32 nrect;
    const struct gl_rect *rect;
};
int  gl_drv_present(struct gl_drawable *dr, const struct gl_present *p, u32 *seq);
/* waits for a fence gl_drv_present returned (the shell's frames-ahead
 * limit, 4.6 step 5); 0, or non-zero: the channel is lost */
int  gl_drv_wait(u32 seq);

/* everything sent so far is kicked and the GPU is done with it (what
 * glFinish does): the shell's swap under vsync, which must not queue its
 * copy behind a frame's work when the display's blank is its deadline.
 * 0, or non-zero: the channel is lost */
int  gl_drv_finish(void);

/* The drawable's swap interval (WGL_EXT_swap_control: 1 at creation, the
 * extension's default; set by wglSwapIntervalEXT on the current context's
 * drawable). The shell reads it at every swap and gives a new drawable of
 * the same window the old one's. */
u32  gl_drv_swap_interval(const struct gl_drawable *dr);
void gl_drv_set_swap_interval(struct gl_drawable *dr, u32 interval);

/* the channel hung (a fence wait timed out): every entry returns at once
 * from then on, present fails (rule 7, 4.3) */
int  gl_drv_lost(void);

#endif /* NV50_GL_DRV_H */
