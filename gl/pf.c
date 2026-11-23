/* SPDX-License-Identifier: MIT */
/*
 * pf.c - the pixel formats' descriptors, their WGL attributes and
 * wglChoosePixelFormatARB's matching (pf.h; docs/history/plans/msaa-plan.md WP1).
 * The rows are gl/caps.c's (gl_caps_pf); the order of a choice is Mesa's
 * (ref/mesa/src/gallium/frontends/wgl/stw_ext_pixelformat.c, read for the
 * semantics: the same criteria, weights and ties).
 */
#include "gl_int.h"
#include "pf.h"
#include "wgl.h"

/* DrvGetProcAddress's question for the WGL rows (gl_drv.h) */
int gl_drv_has_ext(const char *name)
{
    return name && gl_caps_has_ext(name);
}

u32 gl_pf_count(u32 color, int ms)
{
    u32 n, i;
    if (color != GL_DRV_COLOR_BGRA8 && color != GL_DRV_COLOR_B5G6R5) return 0;
    n = gl_caps_pf_count();
    if (ms) return n;
    /* the plain formats lead the table (P-D1) */
    for (i = 1; i <= n && gl_caps_pf(i)->samples == 0; i++)
        ;
    return i - 1;
}

int gl_pf_describe(int i, u32 color, int ms, struct gl_pf_desc *d)
{
    const struct gl_pf *f;
    if (i < 1 || (u32)i > gl_pf_count(color, ms) || !(f = gl_caps_pf((u32)i))) return 1;
    memset(d, 0, sizeof *d);
    d->flags = GL_PF_DRAW_TO_WINDOW | GL_PF_SUPPORT_OPENGL | GL_PF_DOUBLEBUFFER;
    if (color == GL_DRV_COLOR_BGRA8) {
        d->color_bits = 32;
        d->red_bits = 8;   d->red_shift = 16;
        d->green_bits = 8; d->green_shift = 8;
        d->blue_bits = 8;  d->blue_shift = 0;
        d->alpha_bits = 8; d->alpha_shift = 24;
    } else {
        d->color_bits = 16;
        d->red_bits = 5;   d->red_shift = 11;
        d->green_bits = 6; d->green_shift = 5;
        d->blue_bits = 5;  d->blue_shift = 0;
    }
    d->depth_bits = f->depth;
    d->stencil_bits = f->stencil;
    d->samples = f->samples;
    return 0;
}

/* The attribute's value for a format described by d; 0, or GL_PF_E_ATTRIB.
 * *plane: the extension says the attribute ignores the layer plane */
static int value_of(const struct gl_pf_desc *d, int attribute, int *v, int *plane)
{
    *plane = 1;
    switch (attribute) {
    /* the attributes whose text says "<iLayerPlane> is ignored" */
    case WGL_DRAW_TO_WINDOW_ARB: *v = (d->flags & GL_PF_DRAW_TO_WINDOW) != 0; return 0;
    case WGL_DRAW_TO_BITMAP_ARB: *v = 0; return 0;
    case WGL_NEED_PALETTE_ARB: *v = 0; return 0;
    case WGL_NEED_SYSTEM_PALETTE_ARB: *v = 0; return 0;
    case WGL_SWAP_LAYER_BUFFERS_ARB: *v = 0; return 0;
    /* the swap copies and keeps the back buffer, but no descriptor says
     * so (no PFD_SWAP_COPY): undefined, P-D9 */
    case WGL_SWAP_METHOD_ARB: *v = WGL_SWAP_UNDEFINED_ARB; return 0;
    case WGL_NUMBER_OVERLAYS_ARB: *v = 0; return 0;
    case WGL_NUMBER_UNDERLAYS_ARB: *v = 0; return 0;
    }
    *plane = 0;
    switch (attribute) {
    case WGL_ACCELERATION_ARB: *v = WGL_FULL_ACCELERATION_ARB; return 0;      /* an ICD's format */
    case WGL_TRANSPARENT_ARB:
    case WGL_TRANSPARENT_RED_VALUE_ARB: case WGL_TRANSPARENT_GREEN_VALUE_ARB: case WGL_TRANSPARENT_BLUE_VALUE_ARB:
    case WGL_TRANSPARENT_ALPHA_VALUE_ARB: case WGL_TRANSPARENT_INDEX_VALUE_ARB:
        *v = 0;
        return 0;
    /* "If <iLayerPlane> is zero, this is always true" (the main plane is the only one) */
    case WGL_SHARE_DEPTH_ARB: case WGL_SHARE_STENCIL_ARB: case WGL_SHARE_ACCUM_ARB: *v = 1; return 0;
    case WGL_SUPPORT_GDI_ARB: *v = 0; return 0;
    case WGL_SUPPORT_OPENGL_ARB: *v = (d->flags & GL_PF_SUPPORT_OPENGL) != 0; return 0;
    case WGL_DOUBLE_BUFFER_ARB: *v = (d->flags & GL_PF_DOUBLEBUFFER) != 0; return 0;
    case WGL_STEREO_ARB: *v = 0; return 0;
    case WGL_PIXEL_TYPE_ARB: *v = WGL_TYPE_RGBA_ARB; return 0;
    case WGL_COLOR_BITS_ARB: *v = (int)d->color_bits; return 0;
    case WGL_RED_BITS_ARB: *v = (int)d->red_bits; return 0;
    case WGL_RED_SHIFT_ARB: *v = (int)d->red_shift; return 0;
    case WGL_GREEN_BITS_ARB: *v = (int)d->green_bits; return 0;
    case WGL_GREEN_SHIFT_ARB: *v = (int)d->green_shift; return 0;
    case WGL_BLUE_BITS_ARB: *v = (int)d->blue_bits; return 0;
    case WGL_BLUE_SHIFT_ARB: *v = (int)d->blue_shift; return 0;
    case WGL_ALPHA_BITS_ARB: *v = (int)d->alpha_bits; return 0;
    case WGL_ALPHA_SHIFT_ARB: *v = (int)d->alpha_shift; return 0;
    /* no accumulation buffer (E2, P-D12), no auxiliary buffers */
    case WGL_ACCUM_BITS_ARB: case WGL_ACCUM_RED_BITS_ARB: case WGL_ACCUM_GREEN_BITS_ARB: case WGL_ACCUM_BLUE_BITS_ARB:
    case WGL_ACCUM_ALPHA_BITS_ARB: case WGL_AUX_BUFFERS_ARB:
        *v = 0;
        return 0;
    case WGL_DEPTH_BITS_ARB: *v = (int)d->depth_bits; return 0;
    case WGL_STENCIL_BITS_ARB: *v = (int)d->stencil_bits; return 0;
    /* WGL_ARB_multisample: "WGL_SAMPLES_ARB is zero if WGL_SAMPLE_BUFFERS_ARB is zero" */
    case WGL_SAMPLE_BUFFERS_ARB: *v = d->samples > 0; return 0;
    case WGL_SAMPLES_ARB: *v = (int)d->samples; return 0;
    }
    return GL_PF_E_ATTRIB;
}

int gl_pf_attrib(int i, u32 color, int ms, int layer, int attribute, int *value)
{
    struct gl_pf_desc d;
    int v = 0, plane, r;
    if (!value) return GL_PF_E_PARAM;
    if (attribute == WGL_NUMBER_PIXEL_FORMATS_ARB) {
        *value = (int)gl_pf_count(color, ms);
        return GL_PF_OK;
    }
    /* the attribute first: "an invalid attribute" fails whatever the format */
    memset(&d, 0, sizeof d);
    if ((r = value_of(&d, attribute, &v, &plane)) != 0) return r;
    if (gl_pf_describe(i, color, ms, &d)) return GL_PF_E_FORMAT;
    if (layer != 0 && !plane) return GL_PF_E_LAYER;
    value_of(&d, attribute, value, &plane);
    return GL_PF_OK;
}

/* How wglChoosePixelFormatARB takes an attribute (the extension's table;
 * the weights are Mesa's) */
#define M_EXACT 1                       /* differs: the format is dropped */
#define M_BOOL  2                       /* exact, as a boolean (any non-zero value is true) */
#define M_MIN   3                       /* below: dropped; above: weight a unit */
struct match { int attribute; int how; int weight; };
static const struct match matches[] = {
    { WGL_DRAW_TO_WINDOW_ARB, M_BOOL, 0 },
    { WGL_DRAW_TO_BITMAP_ARB, M_BOOL, 0 },
    { WGL_ACCELERATION_ARB, M_EXACT, 0 },
    { WGL_NEED_PALETTE_ARB, M_BOOL, 0 },
    { WGL_NEED_SYSTEM_PALETTE_ARB, M_BOOL, 0 },
    { WGL_SWAP_LAYER_BUFFERS_ARB, M_BOOL, 0 },
    { WGL_SWAP_METHOD_ARB, M_EXACT, 0 },
    { WGL_NUMBER_OVERLAYS_ARB, M_MIN, 4 },
    { WGL_NUMBER_UNDERLAYS_ARB, M_MIN, 4 },
    /* WGL_SHARE_*: "only selected if it has no overlays or underlays or
     * ...": there are none, so they never drop a format (skipped) */
    { WGL_SUPPORT_GDI_ARB, M_BOOL, 0 },
    { WGL_SUPPORT_OPENGL_ARB, M_BOOL, 0 },
    { WGL_DOUBLE_BUFFER_ARB, M_BOOL, 0 },
    { WGL_STEREO_ARB, M_BOOL, 0 },
    { WGL_PIXEL_TYPE_ARB, M_EXACT, 0 },
    { WGL_COLOR_BITS_ARB, M_MIN, 1 },
    { WGL_RED_BITS_ARB, M_MIN, 1 },
    { WGL_GREEN_BITS_ARB, M_MIN, 1 },
    { WGL_BLUE_BITS_ARB, M_MIN, 1 },
    { WGL_ALPHA_BITS_ARB, M_MIN, 1 },
    { WGL_ACCUM_BITS_ARB, M_MIN, 1 },
    { WGL_ACCUM_RED_BITS_ARB, M_MIN, 1 },
    { WGL_ACCUM_GREEN_BITS_ARB, M_MIN, 1 },
    { WGL_ACCUM_BLUE_BITS_ARB, M_MIN, 1 },
    { WGL_ACCUM_ALPHA_BITS_ARB, M_MIN, 1 },
    { WGL_DEPTH_BITS_ARB, M_MIN, 1 },
    { WGL_STENCIL_BITS_ARB, M_MIN, 1 },
    { WGL_AUX_BUFFERS_ARB, M_MIN, 2 },
    /* WGL_ARB_multisample: minimum, the fewest that meet it first */
    { WGL_SAMPLE_BUFFERS_ARB, M_MIN, 2 },
    { WGL_SAMPLES_ARB, M_MIN, 2 },
    { 0, 0, 0 },
};

/* Mesa's scores start at 0x7fffffff and a format whose score is no longer
 * positive is dropped: a cost of that much drops it here */
#define COST_DROP 0x7fffffffll

/* one {attribute, value} pair over every format: dropped[] and cost[] */
static void score(u32 count, u32 color, int ms, int attribute, int want, u8 *dropped, s64 *cost)
{
    const struct match *m;
    struct gl_pf_desc d;
    u32 k;
    int have, plane;
    for (m = matches; m->attribute && m->attribute != attribute; m++)
        ;
    if (!m->attribute) return;          /* ignored by the extension, or unknown: skipped */
    for (k = 0; k < count; k++) {
        if (gl_pf_describe((int)k + 1, color, ms, &d) || value_of(&d, attribute, &have, &plane)) {
            dropped[k] = 1;
            continue;
        }
        if (m->how == M_BOOL) {
            if ((have != 0) != (want != 0)) dropped[k] = 1;
        } else if (m->how == M_EXACT) {
            if (have != want) dropped[k] = 1;
        } else if (have < want) {
            dropped[k] = 1;
        } else {
            cost[k] += ((s64)have - (s64)want) * m->weight;
            if (cost[k] >= COST_DROP) dropped[k] = 1;
        }
    }
}

/* a float list's value as the integer list's: the nearest integer */
static int nearest(float f)
{
    if (f != f) return 0;               /* NaN */
    if (f >= 2147483647.0f) return 0x7fffffff;
    if (f <= -2147483648.0f) return (int)0x80000000u;
    return (int)(f >= 0.0f ? f + 0.5f : f - 0.5f);
}

#define PF_MAX 64                       /* more than gl/caps.c will ever have */

int gl_pf_choose(u32 color, int ms, const int *iattribs, const float *fattribs, u32 max, int *formats, u32 *n)
{
    u8 dropped[PF_MAX];
    s64 cost[PF_MAX];
    u32 order[PF_MAX];
    u32 count, k, j, got = 0;
    if (!n) return GL_PF_E_PARAM;
    *n = 0;
    if (max && !formats) return GL_PF_E_PARAM;
    count = gl_pf_count(color, ms);
    if (count > PF_MAX) count = PF_MAX;
    for (k = 0; k < count; k++) {
        dropped[k] = 0;
        cost[k] = 0;
    }
    if (iattribs)
        for (; iattribs[0]; iattribs += 2) score(count, color, ms, iattribs[0], iattribs[1], dropped, cost);
    if (fattribs)
        for (; fattribs[0] != 0.0f; fattribs += 2) score(count, color, ms, nearest(fattribs[0]), nearest(fattribs[1]), dropped, cost);
    /* the formats left by cost, a tie by number (an insertion sort is
     * stable, as Mesa's bubble sort is) */
    for (k = 0; k < count; k++) {
        if (dropped[k]) continue;
        for (j = got; j > 0 && cost[order[j - 1]] > cost[k]; j--) order[j] = order[j - 1];
        order[j] = k;
        got++;
    }
    for (k = 0; k < got && k < max; k++) formats[k] = (int)order[k] + 1;
    *n = k;
    return GL_PF_OK;
}
