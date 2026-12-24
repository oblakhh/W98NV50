/* SPDX-License-Identifier: MIT */
/*
 * gpu3d.h - a minimal NV84_3D (class 0x8297) driver for running our
 * compiled shader programs on the GTS 250 from Linux (shader/tests/gpu,
 * phase 4). It sits on the core and nv50tool's channel helpers
 * (tools/linux/bringup.c): one channel, VRAM buffers for code, constants
 * and render targets, programs and linkage from sh_nv50_info /
 * sh_nv50_link, immediate-mode draws in screen space, and the push
 * buffer's fence (3D QUERY_GET from the colour ROP) before read-back.
 *
 * Method sequences follow Mesa's nv50 driver (cited in gpu3d.c); what
 * Mesa does not show directly is marked INFERRED there and is what the
 * smoke test (README.md `smoke`) confirms on the card.
 */
#ifndef NV50_GPU3D_H
#define NV50_GPU3D_H

#include "nv50core/core.h"
#include "bringup.h"
#include "shader.h"
#include "interp/interp.h"          /* struct sh_texture */

#define GPU3D_MAX_RT     4
#define GPU3D_MAX_ATTR   16
#define GPU3D_MAX_TEX    16

struct gpu3d {
    struct nv50_core *core;
    struct bringup_chan bc;
    struct nv50_bo *code;               /* VP segment at +0, FP segment at +GPU3D_FP_SEG */
    struct nv50_bo *cb;                 /* constant buffers, 64 KiB each (GPU3D_CB_*) */
    struct nv50_bo *tls, *stack;
    struct nv50_bo *rt[GPU3D_MAX_RT];
    struct nv50_bo *txc;                /* TIC table at +0, TSC table at +0x10000 */
    struct nv50_bo *zeta;               /* Z32_FLOAT, block-linear, when GPU3D_ZETA */
    u32 z_format;                       /* 0: Z32_FLOAT (kind 0x40 + ms); NV_G80_ZETA_FORMAT_Z32_S8_X24_FLOAT:
                                         * kind 0x60 + ms, 8 bytes an element; any other ZETA_FORMAT (the Z24
                                         * ones): 4 bytes an element on kind z_kind; for the zeta
                                         * gpu3d_targets* makes next */
    u32 z_kind;                         /* 0: the kind z_format implies; else this PTE kind, the sample count's
                                         * own (shader-gpu z24: 0x10 + ms, 0x20 + ms) */
    u32 z_flags;                        /* extra NV50_BO_FLAG_* for that zeta (COMPRESS: no CPU mapping,
                                         * gpu3d_depth then returns 0) */
    u32 z_bpp;                          /* the current zeta's bytes an element */
    u32 tiled;                          /* render targets block-linear (tile mode 0) */
    u32 vp_next, fp_next;               /* next free code offset in each segment (a ring) */
    struct nv50_bo *tex[GPU3D_MAX_TEX];
    u32 nrt, w, h, pitch, format, bpp;  /* render targets: pitch-linear, all alike; w x h in pixels */
    u32 ms, ms_x, ms_y;                 /* samples a pixel (1, 2, 4, 8) and the block shifts (core/msaa.h):
                                         * the surfaces hold (w << ms_x) x (h << ms_y) elements, pitch is
                                         * the element row */
    u32 draws;
    u32 rt_kind;                        /* 0: the kind nv50_ms_kind gives; else this kind for the tiled
                                         * 32-bit colour targets gpu3d_targets* makes next (C3: 0x78 at 1x/2x) */
    u32 rt_flags;                       /* extra NV50_BO_FLAG_* for the colour targets gpu3d_targets* makes next;
                                         * with NV50_BO_FLAG_COMPRESS they get no CPU mapping (the core refuses
                                         * one): gpu3d_pixel is then unavailable, read them with a copy */
};

int  gpu3d_open(struct gpu3d *g, struct nv50_core *c);
void gpu3d_close(struct gpu3d *g);

/* n render targets of w x h in format (NV_G80_SURFACE_FORMAT_*) with bpp
 * bytes per pixel, pitch-linear, or block-linear with GPU3D_TILED; with
 * GPU3D_ZETA (implies GPU3D_TILED, as Mesa never pairs a linear colour
 * target with zeta) also a Z32_FLOAT depth buffer, depth test ALWAYS with
 * writes. Replaces the previous ones. */
#define GPU3D_TILED  1u
#define GPU3D_ZETA   2u
int  gpu3d_targets(struct gpu3d *g, u32 n, u32 w, u32 h, u32 format, u32 bpp, u32 flags);
/* the same at `samples` a pixel (docs/history/plans/fsaa-plan.md,
 * core/msaa.h): the targets and the Z buffer (w << ms_x) x (h << ms_y)
 * elements of the multisampled kinds (0x70 / 0x78 / 0x79, 0x40 + ms),
 * block-linear always; MULTISAMPLE_MODE set with them. gpu3d_pixel /
 * gpu3d_depth then take element coordinates. */
int  gpu3d_targets_ms(struct gpu3d *g, u32 n, u32 w, u32 h, u32 format, u32 bpp, u32 samples, u32 flags);
/* MULTISAMPLE_ENABLE: coverage per sample (1) or one value a pixel in every sample (0) */
void gpu3d_multisample(struct gpu3d *g, u32 enable);
void gpu3d_clear(struct gpu3d *g, const float rgba[4]);
void gpu3d_clear_depth(struct gpu3d *g, float z);

/* Code upload (CPU through BAR1) and every per-program and linkage method. */
int  gpu3d_programs(struct gpu3d *g, const struct sh_program *vp, const struct sh_program *fp,
                    const struct sh_nv50_linkage *lk);

/* c-space `space` (SH_NV50_CB_USER / SH_NV50_CB_AUX) of the vertex or
 * fragment program: bound with size round_up(nvec4 * 16, 256), the padding
 * zeroed, data written in-band (CB_ADDR / CB_DATA). */
void gpu3d_constants(struct gpu3d *g, int fragment, u32 space, const float (*v)[4], u32 nvec4);

/* Texture `unit` for the fragment program from an interpreter texture
 * (RGBA32F texels): TIC and TSC entry `unit`, bound to unit `unit` (our
 * compiler's TIC = TSC = sampler index). 2D: pitch-linear; cube maps:
 * block-linear, faces up to 4x4; a depth texture (sh_texture.depth_mode,
 * 2D): its depths (texel x) pitch-linear as R32_FLOAT with the mode's
 * swizzle and the TSC's compare of sh_texture.compare. 0 = bound, 1 = not
 * supported (why). */
int  gpu3d_texture(struct gpu3d *g, u32 unit, const struct sh_texture *t, char *why, size_t whylen);

/* Immediate-mode draw: prim is NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_*; each
 * vertex gives attributes 0..nattr-1 (4 floats each); positions are in
 * window pixels (the viewport transform is off). */
struct gpu3d_vertex { float a[GPU3D_MAX_ATTR][4]; };
void gpu3d_draw(struct gpu3d *g, u32 prim, const struct gpu3d_vertex *v, u32 nv, u32 nattr);
/* a constant buffer word as memory holds it, read through BAR1 */
float gpu3d_cb_word(const struct gpu3d *g, int fragment, u32 space, u32 word);
/* NV50_3D_ISA_FLAGS (init: MUL_ZERO_WINS, as the HAL sets it) */
void gpu3d_isa_flags(struct gpu3d *g, u32 flags);
void gpu3d_point_size(struct gpu3d *g, float size);

/* Fence after rendering and wait; 0 = the render targets can be read. */
int  gpu3d_finish(struct gpu3d *g, u32 timeout_ms);
/* element (x, y) of the target / the Z buffer (pixel (x, y) at 1x) */
const void *gpu3d_pixel(const struct gpu3d *g, u32 rt, u32 x, u32 y);
float gpu3d_depth(const struct gpu3d *g, u32 x, u32 y);
/* the byte offset of element (x, y) in a tile-mode-0 surface of the given element pitch */
size_t gpu3d_tiled_off(u32 pitch, u32 bpp, u32 x, u32 y);

#endif
