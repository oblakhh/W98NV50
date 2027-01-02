/* SPDX-License-Identifier: MIT */
/*
 * g3d.h - NV84_3D (G84_3D, class 0x8297) method sequences shared by the
 * Direct3D HAL (hal32/d3d) and the Linux shader runner
 * (shader/tests/gpu/gpu3d.c), which verified every one of them on the GTS
 * 250 in phase 4 (docs/history/hardware-2026-12-13.md). Mesa references are to
 * ref/mesa/src/gallium/drivers/nouveau/nv50/nv50_<file>.c, method names to
 * core/hw/nv50_3d.h (rnndb g80_3d.xml).
 *
 * Only method emission lives here: buffers, CPU writes and fences belong to
 * the client (VxD ioctls in the HAL, the core library on Linux). 32-bit
 * clients only; needs -Icore -Ishader/include.
 */
#ifndef NV50_G3D_H
#define NV50_G3D_H

#include "pb.h"
#include "shader.h"

/* The fixed buffers of a 3D context, sized as Mesa sizes them
 * (screen.c:835-894): code segments per stage at stage << 19 plus a 4 KiB
 * pad (the GP prefetches past the end); TLS for 4 temporaries per thread
 * (64 B) and the stack for 8 TPs x 2 MPs (0x1540 = 0xf30f00ff on this
 * card), 32 warps of 32 threads; TIC and TSC tables of 2048 entries of 32
 * bytes (screen.c:573-581). */
#define G3D_CODE_SIZE   ((3u << 19) + 0x1000u)
#define G3D_VP_SEG      (0u << 19)
#define G3D_FP_SEG      (2u << 19)
#define G3D_SEG_SIZE    (1u << 19)
/* No geometry programs here: the vertex programs may have their segment too */
#define G3D_VP_SIZE     (2u << 19)
#define G3D_FP_SIZE     (1u << 19)
#define G3D_TLS_SIZE    (64u * 8u * 2u * 32u * 32u)        /* 1 MiB */
#define G3D_TLS_LOG     3u                                 /* log2(64 / 8) */
#define G3D_STACK_SIZE  (8u * 2u * 32u * 64u * 8u)         /* 256 KiB */
#define G3D_STACK_LOG   4u
#define G3D_TXC_SIZE    0x20000u                           /* TIC table, then TSC table */
#define G3D_TSC_OFF     0x10000u
#define G3D_CB_MAX      0x10000u                           /* bytes per constant buffer */

/* The Direct3D HAL's constant buffers: four slots of G3D_CB_MAX in one
 * allocation (`cb` below), defined (CB_DEF_*) and bound (SET_PROGRAM_CB)
 * once by g3d_init, as Mesa defines its uniform buffers once in
 * nv50_screen_init_hwctx (screen.c:522-545) and binds them when a stage
 * first uses one (shader_state.c:69-73); every later upload is CB_ADDR +
 * CB_DATA only (g3d_cb_data). Re-defining or re-binding a buffer between
 * draws, as the HAL did until 2026-11-08, let the constant data of the
 * next draw reach the programs of the one still running: 3DMark2001's
 * Advanced Pixel Shader water multiplied by another draw's c0 in warp-sized
 * blocks (docs/history/hardware-2026-12-13.md 2026-11-08). The sizes are the bound sizes
 * the programs see (reads beyond them return 0, `assume cbound`): the
 * backend's constant contract (shader/backend/nv50/design.md section 1). */
#define G3D_CB_VS_USER       0u                            /* vertex c-space 0: c0..c255 */
#define G3D_CB_FS_USER       1u                            /* fragment c-space 0: c0..c7, FF c0..c15 */
#define G3D_CB_FS_AUX        2u                            /* fragment c-space 1 (SH_NV50_CB_AUX) */
#define G3D_CB_VS_AUX        3u                            /* vertex c-space 1 */
#define G3D_CB_VS_USER_SIZE  4096u                         /* 256 vec4, D3D's vertex constant file */
#define G3D_CB_FS_USER_SIZE  256u                          /* 16 vec4 */
#define G3D_CB_AUX_SIZE      512u                          /* IR_MAX_AUX (24) vec4 rounded to 256 bytes */

struct g3d_bufs {
    gpu_addr code;          /* G3D_CODE_SIZE */
    gpu_addr tls;           /* G3D_TLS_SIZE */
    gpu_addr stack;         /* G3D_STACK_SIZE */
    gpu_addr txc;           /* G3D_TXC_SIZE */
    gpu_addr cb;            /* 4 * G3D_CB_MAX, the HAL layout above; 0: the client binds its own
                             * constant buffers (g3d_cb_bind) */
};

/* screen.c:456-646 after what pb_nv50_hwctx already does (:414-455), the
 * always-off units of shader_state.c:675-683 and state_validate.c:374-428,
 * and a plain draw's state (state.c:117-435): no blending, no depth, no
 * culling, flat shading from the first vertex as D3D wants, z clipped to
 * [0, 1], MUL_ZERO_WINS, the viewport transform off (positions in window
 * pixels), immediate-mode attributes. Clients override what they need. */
void g3d_init(struct pb *p, const struct g3d_bufs *b);
/* VIEW_VOLUME_CLIP_CTRL with the viewport transform on (docs/hw/3d.md
 * "Rasterisation and interpolation", VIEW_VOLUME_CLIP_CTRL; measured by
 * `shader-gpu msaa edge`). Depth and w clip alike under both. G3D_CLIP_FRUSTUM (UNK7 |
 * UNK12_UNK1, Mesa's value without NV50_SCISSORS_CLIPPING, state.c:327-331)
 * also cuts x and y at the viewport's edges: right for gl/, whose viewport
 * edges are pixel edges. G3D_CLIP_SCISSOR (UNK7 alone) leaves x and y of
 * triangles and lines to the scissor and still drops a point whose centre
 * lies outside the viewport: the Direct3D HAL's, whose viewport carries
 * D3D's half pixel, so the frustum's edges run through the centres of the
 * viewport's first row and column. */
#define G3D_CLIP_FRUSTUM 0x1080u
#define G3D_CLIP_SCISSOR 0x0080u
/* G3D_CLIP_SCISSOR_ZCLAMP (UNK7 | DEPTH_CLAMP_NEAR | DEPTH_CLAMP_FAR |
 * UNK12_UNK2): as G3D_CLIP_SCISSOR for x, y and points, but z is not
 * clipped: every fragment's depth is clamped to DEPTH_RANGE, a primitive
 * wholly outside it included (`shader-gpu msaa edge`, docs/hw/3d.md
 * "Rasterisation and interpolation"). The HAL's for XYZRHW draws, whose
 * depths Direct3D clamps to [0, 1] without D3DPMISCCAPS_CLIPTLVERTS.
 * Under DEPTH_CLAMP_* alone (0x0098) a primitive wholly outside the range
 * is still dropped, under UNK12_UNK1 (0x1098) x and y are cut as under
 * G3D_CLIP_FRUSTUM. */
#define G3D_CLIP_SCISSOR_ZCLAMP 0x2098u
/* ZETA_COMP_ENABLE and RT_COMP_ENABLE(0..7): g3d_init sets them to 1 as
 * Mesa does (nv50_screen.c:464-469); 0 only for the card test that asks
 * whether they matter (shader-gpu comp). */
#define G3D_COMP_ENABLE_WORDS 11
void g3d_comp_enable(struct pb *p, u32 on);

/* A colour render target: block-linear tile mode 0 (w in pixels) or pitch
 * (pitch in bytes). A depth buffer needs block-linear colour targets: the
 * G92 raises RT_LINEAR_WITH_ZETA otherwise (docs/history/hardware-2026-12-13.md 2026-11-03). */
struct g3d_rt {
    gpu_addr addr;
    u32 format;             /* NV_G80_SURFACE_FORMAT_* */
    u32 tiled;
    u32 pitch;              /* pitch layout only */
};

/* nv50_validate_fb (state_validate.c:20-147): n targets of w x h pixels,
 * the screen scissor, RT i -> fragment output i, and the viewport
 * rectangle clears use (CLEAR_RECT_VIEWPORT) and the scissor of draws set
 * to the whole target. Multisampled targets (docs/history/plans/fsaa-plan.md
 * 1.3, core/msaa.h): RT_HORIZ / RT_VERT take the element size w << ms_x,
 * h << ms_y (Mesa nv50_surface_from_miptree shifts the surface's size);
 * the scissors and the viewport stay in pixels. ms_x = ms_y = 0 for
 * single-sampled targets. */
void g3d_targets(struct pb *p, u32 n, const struct g3d_rt *rt, u32 w, u32 h, u32 ms_x, u32 ms_y);
/* the depth buffer (block-linear tile mode 0), or none (addr 0); the
 * element size as above */
void g3d_zeta(struct pb *p, gpu_addr addr, u32 format, u32 w, u32 h, u32 ms_x, u32 ms_y);
/* MULTISAMPLE_MODE (the targets' sample layout, NV50_3D_MULTISAMPLE_MODE_*
 * = core/msaa.h nv50_ms_mode), emitted after the targets as
 * nv50_validate_fb does; and MULTISAMPLE_ENABLE (multisample
 * rasterization: coverage per sample; off, a multisampled target gets one
 * value a pixel replicated; the rasterizer CSO's `multisample`,
 * state.c:254). g3d_init leaves both at 1X1 / 0. */
void g3d_ms_mode(struct pb *p, u32 mode);
void g3d_ms_enable(struct pb *p, u32 enable);
/* the sample mask (bit n: sample n is written), as
 * nv50_validate_sample_mask: the 16-bit mask into all four MSAA_MASK
 * words; g3d_init leaves 0xffff (every sample) */
void g3d_sample_mask(struct pb *p, u32 mask);
/* MULTISAMPLE_CTRL (docs/history/plans/msaa-plan.md 3.5): alpha to coverage (bit 0)
 * and alpha to one (bit 4), from the blend CSO as nv50_blend_state_create
 * does (nv50_state.c:196-201); g3d_init leaves 0. What the card does with
 * them is not measured yet (the plan's A1, A2) */
void g3d_ms_ctrl(struct pb *p, u32 alpha_to_coverage, u32 alpha_to_one);

/* nv50_clear (surface.c:457-562): all four components of targets 0..n-1 */
void g3d_clear_color(struct pb *p, u32 n, const float rgba[4]);
void g3d_clear_depth(struct pb *p, float z);
/* nv50_clear with a scissor state: what `buffers` says (G3D_CLEAR_*) of
 * colour target 0 and the depth/stencil buffer, inside (x0,y0)-(x1,y1)
 * through SCREEN_SCISSOR, which is then put back to the target's w x h.
 * The clear rectangle is also bounded by viewport 0 (CLEAR_RECT_VIEWPORT,
 * g3d_init). */
#define G3D_CLEAR_COLOR   1u
#define G3D_CLEAR_DEPTH   2u
#define G3D_CLEAR_STENCIL 4u
void g3d_clear(struct pb *p, u32 buffers, const float rgba[4], float z, u32 stencil, u32 x0, u32 y0, u32 x1, u32 y1,
               u32 w, u32 h);

/* nv50_vertprog_validate / nv50_fragprog_validate (shader_state.c:159-250)
 * and nv50_fp_linkage_validate (:556-596) for programs whose code the
 * client has written at vp_off / fp_off of the code segments: first
 * CODE_CB_FLUSH, then every per-program and linkage method. */
void g3d_programs(struct pb *p, const struct sh_nv50_info *vi, u32 vp_off, const struct sh_nv50_info *fi,
                  u32 fp_off, const struct sh_nv50_linkage *lk);

/* CB_DEF_ADDRESS / SET_PROGRAM_CB (shader_state.c:44-106,
 * screen.c:522-540): constant buffer `buf` (0..127) at addr with `size`
 * bytes (a multiple of 256, at most G3D_CB_MAX) as c-space `space` of the
 * vertex or fragment stage. Not between draws that use the buffer: see
 * G3D_CB_VS_USER above (g3d_init does it once for the HAL's buffers). */
void g3d_cb_bind(struct pb *p, u32 buf, gpu_addr addr, u32 size, int fragment, u32 space);
/* in-band data (CB_ADDR, non-incrementing CB_DATA: transfer.c
 * nv50_cb_bo_push, shader_state.c:74-85): `words` words at word offset
 * `first` of buffer `buf`, then zeros up to `fill` words in total (fill <=
 * words: none). The only method sequence that touches a bound buffer
 * between draws. */
void g3d_cb_data(struct pb *p, u32 buf, u32 first, const u32 *data, u32 words, u32 fill);
/* The same upload as g3d_cb_data(p, buf, 0, data, words, fill), sent as
 * a difference: `shadow` holds the buffer's words as the methods already
 * in the stream leave them (max(words, fill) of them), and only the runs
 * of words that differ go out, each as CB_ADDR + CB_DATA, runs at most
 * G3D_CB_GAP equal words apart merged; shadow is updated. In stream order
 * with the draws like every CB_DATA (APS water, above), so a draw sees the
 * buffer as shadow says. Returns the words sent (2026-11-09: whole sets
 * per draw were 314 KB a frame in 3DMark2001's Car Chase). */
#define G3D_CB_GAP 3u
u32  g3d_cb_update(struct pb *p, u32 buf, u32 *shadow, const u32 *data, u32 words, u32 fill);

/* After the client wrote TIC/TSC entries (and texels) with the CPU:
 * TIC_FLUSH, TSC_FLUSH, then nv50_texture_barrier (context.c:53-56)
 * (tex.c:299-302, 364, 444; INFERRED for CPU writes, verified in phase 4) */
void g3d_tex_flush(struct pb *p);
/* entry tic / tsc of the tables as texture unit `unit` of `stage`
 * (0 vertex, 1 geometry, 2 fragment) */
void g3d_tex_bind(struct pb *p, u32 stage, u32 unit, u32 tic, u32 tsc);

#endif
