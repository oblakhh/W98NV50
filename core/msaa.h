/* SPDX-License-Identifier: MIT */
/*
 * msaa.h - the multisampling model (docs/history/plans/fsaa-plan.md, T10): how
 * a multisampled surface is laid out on the G92, the PTE kinds and the 3D
 * engine's mode per sample count, the 2D engine's blit parameters for the
 * resolve (multisampled -> one value a pixel) and for the upload the other
 * way, the sample positions, and the video memory a forced level costs.
 *
 * One model for every client: nv50hal.dll allocates and resolves with it
 * (hal32/d3d/shadow.c), the conformance scenes compute their expected
 * edge coverage from the sample positions (tools/win98/d3d8test), and the
 * card test of step F1 (shader/tests/gpu/msaa_gpu.c) checks every formula
 * against the hardware. Portable (CLAUDE.md rule 2), no C library, 32-bit
 * arithmetic (the CRT-less Win98 tools link it); core/tests/test_msaa.c
 * tests every rule against Mesa's nv50 driver.
 *
 * The layout (envytools g80-surface; Mesa nv50_miptree.c): a surface of
 * `samples` samples a pixel is an ordinary block-linear surface of
 * (w << ms_x) x (h << ms_y) elements, one element per sample, with
 * MULTISAMPLE_MODE saying how the elements of a block map to a pixel's
 * samples; the render target and zeta formats carry no sample count.
 */
#ifndef NV50CORE_MSAA_H
#define NV50CORE_MSAA_H

#include "nv50core/types.h"

#define NV50_MS_MAX 8u

/* 1 (none) or the power of two at or below n inside 2..NV50_MS_MAX; the
 * DX8 multisample type number (D3DMULTISAMPLE_n_SAMPLES = n) goes through
 * it too (3 -> 2) */
u32 nv50_ms_level(u32 n);

/* ms_x, ms_y: the block a pixel occupies is (1 << ms_x) x (1 << ms_y)
 * elements (Mesa nv50_miptree_init_ms_mode: 2x = 2x1, 4x = 2x2, 8x = 4x2) */
u32 nv50_ms_shift_x(u32 samples);
u32 nv50_ms_shift_y(u32 samples);

/* NV50_3D_MULTISAMPLE_MODE_* for the sample count (1X1, 2X1, 2X2, 4X2) */
u32 nv50_ms_mode(u32 samples);

/* The PTE kind (storage type) of a multisampled surface from the
 * single-sample kind the driver uses today (Mesa nv50_mt_choose_storage_type
 * with ms = log2(samples), the compression bits cleared): colour 0x70 ->
 * 0x70 (2x), 0x78 (4x), 0x79 (8x); Z32_FLOAT 0x40 -> 0x40 + ms; Z32_S8
 * 0x60 -> 0x60 + ms; Z24_S8 0x20 -> 0x20 + ms (the scaled 24-bit
 * buffer of hal32/design.md 14, not Mesa's: its kinds are 0x28 + ms with
 * bank swizzle); colour of 16 bits (and less) an element stays 0x70
 * at every count (Mesa's `case 16: case 8:`). `bpp` is the element's
 * bits. All of them are "no bank swizzle" kinds the core's untyped heap
 * takes (core/mmu.c, core/bo.c). Other bases: unchanged. */
u32 nv50_ms_kind(u32 base_kind, u32 bpp, u32 samples);

/* The element row in bytes (64-aligned, the 2D engine's and tile mode
 * 0's pitch) and the rows (rounded up to the 4-row GOB) of the surface a
 * w x h picture at bpp bits a pixel takes at `samples`; their product. */
u32 nv50_ms_pitch(u32 w, u32 bpp, u32 samples);
u32 nv50_ms_rows(u32 h, u32 samples);
u32 nv50_ms_surface_bytes(u32 w, u32 h, u32 bpp, u32 samples);
/* the 8x resolve's intermediate (2w x h, single-sample kind); 0 below 8x */
u32 nv50_ms_temp_bytes(u32 w, u32 h, u32 bpp, u32 samples);

/* Sample i of `samples` (docs/history/plans/fsaa-plan.md 1.1, Mesa
 * nv50_context_get_sample_position and nv50_tex.c msaa_sample_xy_offsets):
 * its position in the pixel as 1/16 pixel from the top-left corner
 * (x16, y16) and its element inside the pixel's block (ex, ey). 1 and
 * the values, 0 if there is no such sample. What the card really does is
 * measured by F1 (and reported by the conformance scenes). */
int nv50_ms_sample_pos(u32 samples, u32 i, u32 *x16, u32 *y16, u32 *ex, u32 *ey);
/* the sample at element (ex, ey) of a block, or -1 */
int nv50_ms_sample_at(u32 samples, u32 ex, u32 ey);

/* Of the `samples` sample positions of pixel (px, py), how many lie
 * inside the triangle v (three points in 1/16 pixel units, any winding).
 * *on_edge (may be NULL) gets 1 when a sample lies exactly on an edge,
 * where the fill rule decides and this count does not. For the
 * conformance scenes (d3d8test fsaa, shader-gpu msaa). */
u32 nv50_ms_tri_cover(u32 samples, const s32 v[3][2], u32 px, u32 py, int *on_edge);

/* One 2D-engine BLIT (pushbuf/pb_nv50.h pb_nv50_2d_blit_ctl): the control
 * word, the destination rectangle (at 0, 0) and the source surface's
 * element size the 2D source surface is described with, the steps and
 * the source origin in 32.32 (the integer parts signed: a replication
 * upload starts half a block before the first element). */
struct nv50_ms_blit {
    u32 control;            /* NV50_2D_BLIT_CONTROL: FILTER_* | ORIGIN_* */
    u32 dw, dh;             /* destination elements written, from (0, 0) */
    u32 tw, th;             /* the destination surface's size in elements */
    u32 sw, sh;             /* the source surface's size in elements */
    u32 du_int, du_frac;    /* BLIT_DU_DX */
    u32 dv_int, dv_frac;    /* BLIT_DV_DY */
    s32 sx_int;             /* BLIT_SRC_X (signed int part, rnndb g80_2d.xml "int") */
    u32 sx_frac;
    s32 sy_int;
    u32 sy_frac;
};

/* The resolve (docs/history/plans/fsaa-plan.md 1.4): the 2D engine's bilinear
 * filter over the big surface, the source origin at the centre of each pixel's
 * block so the tap averages it (Mesa nv50_blit_eng2d: du_dx = 1 << ms_x,
 * srcx = (x << ms_x) + (1 << ms_x) / 2, ORIGIN_CORNER). 2x and 4x take
 * one pass from the multisampled surface into the w x h picture; 8x (a
 * 4 x 2 block, more than one tap averages) takes two: pass 0 from the 8x
 * surface into a 2w x h intermediate (each element the mean of a 2 x 2
 * quarter of the block), pass 1 from the intermediate into the picture
 * (pairs averaged), each pass an exact box mean. `phase16` is added to
 * the source origin in 1/16 element on both axes: 0 is Mesa's origin,
 * NV50_MS_RESOLVE_PHASE16 what the card was measured to want (F1 sweeps
 * it; until it ran, Mesa's). `pass` counts from 0. */
u32  nv50_ms_resolve_passes(u32 samples);
void nv50_ms_resolve_blit(u32 w, u32 h, u32 samples, u32 pass, s32 phase16, struct nv50_ms_blit *b);
#define NV50_MS_RESOLVE_PHASE16 0   /* F1 (docs/history/plans/fsaa-plan.md): the bilinear filter's phase, 0 = Mesa's origin */

/* The first column and row of a forced level's picture
 * (hal32/design.md 15). An application that does not know of the samples
 * draws from (0, 0), which is the centre of the first pixel: the samples
 * left of the first column's centres and above the first row's lie outside
 * its picture and keep what the memory held. These blits give the column,
 * the row and the pixel in both the mean of the other samples, those of a
 * pixel's right half, lower half and lower right quarter (every sample
 * lies off the centre lines, and each half is whole elements of the
 * block). i counts from 0 to NV50_MS_EDGE_BLITS - 1, in this order, on
 * the resolve's source and destination: after the only pass at 2x and 4x,
 * between the two at 8x (into the intermediate, where the pixel's left
 * element takes its right one's samples). */
#define NV50_MS_EDGE_BLITS 3u
void nv50_ms_edge_blit(u32 w, u32 h, u32 samples, u32 i, struct nv50_ms_blit *b);

/* The upload the other way (a Blt or Lock wrote the linear picture; the
 * next draw needs it in every sample): a point-sampled blit replicating
 * pixel (x, y) into its whole block. Rule NV50_MS_UPLOAD_CENTER uses the
 * measured point-sampling rule of docs/history/hardware-2026-12-13.md 2026-11-02 (the engine
 * takes source floor(SRC + i * DU + 1/2); ORIGIN_CENTER): DU = 1 / N and
 * SRC = -(1/2 - 1/(2N)), so element i reads pixel floor(i / N) with the
 * position never on a half. Rule NV50_MS_UPLOAD_CORNER is the untested
 * alternative (ORIGIN_CORNER, SRC 0: floor(i / N) if the corner origin
 * drops the + 1/2). F1 tries both; the HAL uses NV50_MS_UPLOAD_RULE. */
#define NV50_MS_UPLOAD_CENTER 0
#define NV50_MS_UPLOAD_CORNER 1
#define NV50_MS_UPLOAD_RULE   NV50_MS_UPLOAD_CENTER
void nv50_ms_upload_blit(u32 w, u32 h, u32 samples, u32 rule, struct nv50_ms_blit *b);

/* Video memory (bytes) the 3D surfaces of a full-screen chain take at a
 * level (docs/history/plans/fsaa-plan.md 1.5): `buffers` back buffers drawn
 * into (their shadows at `samples`), one Z buffer at `samples` (Z32_FLOAT,
 * with S8 when `stencil`), and the 8x intermediates; at samples 1 what today's
 * shadows and Z take. 0xffffffff when it does not fit the number. The
 * tab's line and the HAL's fallback use it. */
u32 nv50_fsaa_cost(u32 w, u32 h, u32 bpp, u32 samples, u32 stencil, u32 buffers);
/* the largest level at or below `samples` whose cost fits `budget`
 * (down to 1, which always fits) */
u32 nv50_fsaa_fit(u32 w, u32 h, u32 bpp, u32 samples, u32 stencil, u32 buffers, u32 budget);

/* The samples alpha to coverage (MULTISAMPLE_CTRL bit 0) covers for an
 * alpha of alpha8/255 at window pixel (x, y), y counted from the top of
 * the stored picture (the card's window coordinates; gl/'s rows are
 * height - 1 - GL's y): bit s for nv50_ms_sample_pos's sample s.
 * Measured on card B (gl-gpu msprobe taa, every alpha at 2x, 4x and 8x,
 * 2026-12-01; docs/hw/3d.md "In OpenGL"): the 2 x 2 pixels of a quad
 * together take k = (alpha8 x 4N + 128) / 256 of their 4N samples, the
 * levels dealt in turn to the pixels (0,0), (1,1), (1,0), (0,1) of the
 * quad, each pixel adding its samples in a fixed order (4x: 3, 0, 1, 2).
 * A float alpha covers what its 8-bit value rounded to nearest covers.
 * At one sample (never used, TD6) it answers 1 for alpha8 >= 128. */
u32 nv50_ms_a2c_mask(u32 samples, u32 alpha8, u32 x, u32 y);

/* Transparency antialiasing (docs/history/plans/transparency-aa-plan.md TD1-TD12):
 * while the switch (api.h NV50_FLAG_TAA) is on, an alpha-tested draw into
 * a target rasterized by samples gets the 3D engine's alpha to coverage
 * (MULTISAMPLE_CTRL bit 0) instead of the alpha test, of an alpha the
 * pixel program sharpens first (nv50_taa_sharp_*), so that a cutout's
 * edge covers samples by its alpha. One rule for nv50hal.dll
 * (hal32/d3d/draw.c emit_rs) and nv50gl.dll (gl/hwstate.c), in GL's
 * numbers: the comparison is NV50_3D_ALPHA_TEST_FUNC_* (GL_NEVER 0x200 ..
 * GL_ALWAYS 0x207, the HAL's gl_cmp makes them), the reference a 16-bit
 * fraction (Direct3D's ALPHAREF x 257, GL's clamped float x 65535
 * rounded). It applies when
 *   - the switch is on and the application's alpha test is on,
 *   - the draw is the application's primitive (not gl/'s meta quads, not
 *     the HAL's z pass),
 *   - the target has 4 or 8 samples and MULTISAMPLE_ENABLE is 1 (never
 *     at 1x, TD5 and TD6; not at 2x, whose three levels dithered over
 *     2 x 2 pixels are too coarse, the owner 2026-12-02),
 *   - the application's own alpha to coverage and alpha to one are off
 *     (GL 1.3 4.1.3's operations),
 *   - the function is GREATER or GEQUAL (TD4) and the reference inside
 *     NV50_TAA_REF_LO..NV50_TAA_REF_HI inclusive (TD3: 1/4 to 3/4),
 *   - blending is off or ONE, ZERO with ADD (TD1).
 * Callers fill the structure field by field (CLAUDE.md rule 2). */
#define NV50_TAA_A2C    1u      /* MULTISAMPLE_CTRL ALPHA_TO_COVERAGE */
#define NV50_TAA_TEST   2u      /* ALPHA_TEST_ENABLE 1 */
#define NV50_TAA_SHARPEN 4u     /* the pixel program sharpens its alpha first (nv50_taa_sharp_*) */
#define NV50_TAA_REF_LO 0x4000u /* TD3: 1/4 of 0xffff (ALPHAREF 64 = 0x4040, GL 0.25 = 0x4000) */
#define NV50_TAA_REF_HI 0xc000u /* 3/4 (ALPHAREF 191 = 0xbfbf, GL 0.75 = 0xbfff) */
#define NV50_TAA_MIN_SAMPLES 4u /* 4x and 8x only (the owner, 2026-12-02) */

/* The registry DWORD TaaVariant (HKLM\Software\W98NV50\nv50), a switch
 * for comparison and debugging with no place in the tab: absent, 0 and
 * every value not named here are the default, the alpha sharpened with
 * its width from the derivatives (the owner, 2026-12-02). Its low byte
 * names the variant, bits 8-15 the sharpened alpha's width. */
#define NV50_TAA_VARIANT_DEFAULT 0u     /* the default: NV50_TAA_VARIANT_SHARPEN by the derivatives */
#define NV50_TAA_VARIANT_REPLACE 2u     /* plain alpha to coverage instead of the alpha test (for comparison) */
#define NV50_TAA_VARIANT_SHARPEN 3u     /* the sharpened alpha at the width of bits 8-15 (for debugging) */
#define NV50_TAA_VARIANT_KIND(v) ((v) & 0xffu)
#define NV50_TAA_VARIANT_WIDTH(v) (((v) >> 8) & 0xffu)  /* SHARPEN's width: 0 and 255 the derivatives', 1..254 the
                                                         * constant k */
/* TaaVariant asks for plain alpha to coverage (else the sharpened alpha) */
#define NV50_TAA_VARIANT_IS_REPLACE(v) (NV50_TAA_VARIANT_KIND(v) == NV50_TAA_VARIANT_REPLACE)

struct nv50_taa_in {
    u32 on;                     /* the setting's NV50_FLAG_TAA */
    u32 variant;                /* TaaVariant (NV50_TAA_VARIANT_*) */
    u32 samples;                /* the bound target's samples a pixel (1, 2, 4, 8) */
    u32 ms_enable;              /* MULTISAMPLE_ENABLE as the caller emits it */
    u32 alpha_test;             /* the application's alpha test enable */
    u32 func;                   /* NV50_3D_ALPHA_TEST_FUNC_* */
    u32 ref16;                  /* the reference, 0..0xffff */
    u32 blend_plain;            /* blending off, or ONE, ZERO with ADD on both colour and alpha */
    u32 app_ms_ops;             /* GL: the application's alpha to coverage or alpha to one in effect */
    u32 driver_pass;            /* a pass of the driver's own (gl/ meta, the HAL's z pass) */
};

/* What to emit: NV50_TAA_TEST alone (the application's test as it is),
 * NV50_TAA_A2C | NV50_TAA_SHARPEN (the default: alpha to coverage of the
 * sharpened alpha instead of the test), NV50_TAA_A2C (TaaVariant 2: of
 * the plain alpha), or 0 (no alpha test, nothing to do). */
u32 nv50_taa(const struct nv50_taa_in *in);

/* The sharpened alpha (docs/history/plans/transparency-aa-plan.md TA5b): the
 * pixel program remaps its alpha steeply around the alpha
 * test's reference before the coverage, so that a texel's inside stays
 * solid and only a narrow band at the edge covers part of the samples:
 *
 *     alpha' = sat((alpha - c) k + 128/255),   c = (4 P - 1) / 1020
 *
 * 128/255 is the alpha whose coverage is half the samples (a quad's 2N
 * of 4N, nv50_ms_a2c_mask). P is the smallest 8-bit alpha the test
 * passes (nv50_taa_pass8), c a quarter of an 8-bit step below it: an
 * 8-bit alpha at P covers more than half, one at P - 1 less, as the test
 * decides, and no 8-bit alpha lands half-way between two levels for an
 * even k. k is a constant (the width 1..254) or 1 / max(fwidth(alpha),
 * 1/1024) with fwidth = |d alpha/dx| + |d alpha/dy| of the pixel's quad
 * (NV50_TAA_SHARP_DERIV): the band is then about a pixel wide whatever
 * the magnification. The programs take the width and P in their keys
 * (shader/frontend/a2c.c). */
#define NV50_TAA_SHARP_DERIV   0xffu
#define NV50_TAA_SHARP_EPS     1024u                 /* fwidth's floor is 1 / this */
/* the width TaaVariant `variant` asks for: k 1..254 (TaaVariant 3 with a
 * width), else NV50_TAA_SHARP_DERIV */
u32 nv50_taa_sharp_width(u32 variant);
/* P: the smallest 8-bit alpha a/255 that passes the test `func` (GEQUAL
 * or GREATER) against ref16 / 65535 (Direct3D's ALPHAREF r: r under
 * GEQUAL, r + 1 under GREATER; GL 0.5: 128 for both) */
u32 nv50_taa_pass8(u32 func, u32 ref16);
/* The model (for the conformance scenes): 255 alpha' of an 8-bit alpha
 * a8, rounded to the 8-bit value the coverage takes (docs/hw/3d.md: a
 * float alpha covers what its 8-bit value rounded to nearest covers).
 * fw8 is fwidth in 8-bit steps (|dx| + |dy| of the quad's 8-bit alphas),
 * read only for NV50_TAA_SHARP_DERIV. Returns the lower of the two
 * candidates and *hi the higher (may be NULL): they differ when the
 * exact value lies within 1/64 of half-way, where the card's float
 * arithmetic decides. */
u32 nv50_taa_sharp_alpha8(u32 a8, u32 pass8, u32 width, u32 fw8, u32 *hi);
/* The same decision in words for the log lines of TD10: "alpha to
 * coverage of the sharpened alpha, the test replaced", "alpha to
 * coverage, the test replaced", or "not taken (<why>)"; "no alpha test"
 * when there is none. A static string. */
const char *nv50_taa_why(const struct nv50_taa_in *in);
/* "NEVER" .. "ALWAYS" for an NV50_3D_ALPHA_TEST_FUNC_* value, "?" else */
const char *nv50_taa_func_name(u32 func);

#endif
