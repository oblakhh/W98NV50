/* SPDX-License-Identifier: MIT */
/*
 * pf.h - the pixel formats as a shell offers them (docs/history/plans/msaa-plan.md
 * WP1, P-D1, P-D5, P-D6, P-D9): the descriptor of each format at the
 * desktop's colour format, every attribute of WGL_ARB_pixel_format and
 * WGL_ARB_multisample, and wglChoosePixelFormatARB's matching and order.
 * Portable and host-tested (gl/tests/test_gl_pf.c); the functions with
 * Win32 types (SetLastError, HDC) are gl32/wgl.c's.
 *
 * Nothing here depends on gl/'s screen state beyond the options word that
 * selects pending rows (gl/caps.c gl_caps_pf_count, GL_OPT_EXT_TEST, which
 * gl32 never sets): the calls work before gl_drv_open, after gl_drv_close
 * and with no context current (P-D4: a program gets the WGL functions
 * through a dummy window's context and calls them once it is gone).
 *
 * A format is numbered from 1 in gl/caps.c's order (gl_caps_pf): the plain
 * formats first, the ones with samples after them (P-D1). `color` is the
 * desktop's GL_DRV_COLOR_* (0: no formats on this desktop); `ms` is the
 * shell's GlMsFormats (0: the plain formats only).
 */
#ifndef NV50_GL_PF_H
#define NV50_GL_PF_H

#include "gl_drv.h"

/* the descriptor's flags, at PIXELFORMATDESCRIPTOR's PFD_* values */
#define GL_PF_DOUBLEBUFFER   0x00000001u
#define GL_PF_DRAW_TO_WINDOW 0x00000004u
#define GL_PF_SUPPORT_OPENGL 0x00000020u

/* what a format's PIXELFORMATDESCRIPTOR says (gl32/icd.c pf_fill), and its
 * samples (which a descriptor has no field for: a format with samples
 * describes as its twin, P-D1) */
struct gl_pf_desc {
    u32 flags;                          /* GL_PF_*: window, OpenGL, double-buffered */
    u32 color_bits;                     /* 32 (BGRA8, alpha included, as the descriptors say) or 16 */
    u32 red_bits, red_shift, green_bits, green_shift, blue_bits, blue_shift, alpha_bits, alpha_shift;
    u32 depth_bits, stencil_bits;
    u32 samples;                        /* 0: none (WGL_SAMPLE_BUFFERS_ARB 0), else 2, 4, 8 */
};

/* the formats this desktop gets: gl/caps.c's rows in force, the plain ones
 * alone for ms 0; none for a colour of 0 */
u32 gl_pf_count(u32 color, int ms);

/* format i's descriptor; 0, or non-zero: no such format (d untouched) */
int gl_pf_describe(int i, u32 color, int ms, struct gl_pf_desc *d);

/* what the WGL functions answer; gl32 turns each into its Win32 error */
#define GL_PF_OK       0
#define GL_PF_E_FORMAT 1                /* ERROR_INVALID_PIXEL_FORMAT: i not 1..count */
#define GL_PF_E_ATTRIB 2                /* ERROR_INVALID_DATA: an attribute neither extension names */
#define GL_PF_E_LAYER  3                /* ERROR_INVALID_DATA: a layer plane other than 0 (there are none) */
#define GL_PF_E_PARAM  4                /* ERROR_INVALID_DATA: no place for the answer */

/* wglGetPixelFormatAttribivARB's answer for one attribute of format i on
 * layer plane `layer`: WGL_NUMBER_PIXEL_FORMATS_ARB is the count whatever i
 * and layer are (the extension: "ignored"; the Serious Engine asks it with
 * i 0); the attributes the extension says ignore the plane are answered
 * for any layer, the others fail with GL_PF_E_LAYER for a layer other than
 * 0. The values are P-D9's: no more than the descriptor says */
int gl_pf_attrib(int i, u32 color, int ms, int layer, int attribute, int *value);

/* wglChoosePixelFormatARB (P-D6, Mesa's stw_ext_pixelformat.c): an exact
 * attribute that differs drops a format, a minimum one that is not met
 * drops it and its excess costs Mesa's weight a unit; the formats left in
 * the order of their cost, a tie by number; at most `max` of them into
 * `formats`, their number into *n. The lists are {attribute, value} pairs
 * ended by an attribute 0, NULL as empty; the float list taken as the
 * integer one (the value rounded to the nearest integer). An attribute the
 * extension says is ignored (the count, the shifts, the transparency, the
 * shares) and one neither extension names (the Serious Engine's 3dfx
 * ones) are skipped, as Mesa does. GL_PF_OK (also with no match: *n 0),
 * or GL_PF_E_PARAM (n NULL, or formats NULL with max > 0) */
int gl_pf_choose(u32 color, int ms, const int *iattribs, const float *fattribs, u32 max, int *formats, u32 *n);

#endif /* NV50_GL_PF_H */
