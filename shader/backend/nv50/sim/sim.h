/* SPDX-License-Identifier: MIT */
/*
 * sim.h - a minimal NV50 (Tesla) shader ISA simulator for the backend
 * tests (Linux only; not part of libshader).
 *
 * It decodes instructions with the field definitions and opcode tables of
 * envytools' machine description (ref/envytools/envydis/g80.c, as of
 * f102b82), copied into sim.c with line references, and NOT from the
 * backend's encoder tables (shader/backend/nv50/isa.h), so that an
 * encoding mistake in the backend shows up as a decode error or a wrong
 * result here. It executes one thread: one vertex or one pixel.
 *
 * Only the subset of instructions the backend emits is executed; every
 * other instruction g80.c knows decodes to "unsupported" and stops the
 * run with an error, and bit patterns g80.c does not know are reported
 * as unknown.
 *
 * Where the references do not document the hardware's behaviour, the
 * model follows measurements on the GTS 250 (shader/tests/gpu, `assume`
 * and the probes; docs/history/hardware-2026-12-13.md); a new unmeasured guess is marked
 * "ASSUMPTION" in sim.c and listed in shader/backend/nv50/design.md
 * section 6 (none is left).
 */
#ifndef NV50_SH_SIM_H
#define NV50_SH_SIM_H

#include "nv50core/types.h"
#include "shader.h"
#include "interp/interp.h"
#include <stddef.h>

enum nv50_sim_ptype { NV50_SIM_VP = 1, NV50_SIM_FP = 4 };   /* g80.c VP / FP */

/* Arithmetic is bit-exact: envytools' nvhw models of the G80-family FP
 * ALU and SFU (nvhw/SOURCE), used the way hwtest/g80_fp.cc and g80_sfu.cc
 * check them against silicon. Mode bits select hardware behaviour; all 0
 * is IEEE multiplication and the G92 saturate:
 *   zero_wins  ISA_FLAGS (3D method 0x1690) bit 16 MUL_ZERO_WINS: 0 * x = +0
 *              in mul and mad, also for x = NaN / inf (rnndb g80_3d.xml).
 *              The HAL sets it for D3D programs (backend/nv50/design.md
 *              section 2), so the backend tests run with zero_wins = 1.
 *   sat_fnz    saturate flushes NaN to 0: true from GT200 on (g80_fp.cc
 *              "fnz"), false on G92. Only used to classify mismatches.
 *   sfu_libm   rcp / rsqrt / lg2 / ex2 / sin / cos return correctly rounded
 *              libm values instead of the hardware approximation. Only
 *              used to classify mismatches (SFU precision flipping a
 *              comparison, floor or texel choice).
 *   mad_rn     mad rounds the product to nearest before the add (the
 *              interpreter's mul + add) instead of the hardware's product
 *              truncation (nvhw/fp.c fp32_mad). Only used to classify.
 *   minmax_libm  min / max of two zeros return the first operand (glibc)
 *              instead of the hardware's sign rule. Only used to classify. */
struct nv50_sim {
    int ptype;
    u32 gpr_limit;               /* REG_ALLOC_TEMP: $r >= limit read 0, writes dropped */
    int zero_wins;
    int sat_fnz;
    int sfu_libm;
    int mad_rn;
    int minmax_libm;
    u32 tex_weight_bits;         /* linear filter weights rounded to 1/2^n (sh_texture.weight_bits);
                                  * 0 = the textures' own setting. The card: 8 (gpu runner) */
    u32 r[128];
    u8  tex_pending[128];        /* 1 + the first destination register of the texture fetch that
                                    writes this register and has not been waited for; 0 = none */
    u8  in_tex_write;
    u8  hazard;                  /* an ALU wrote a register in tex_pending (reported as an error) */
    u8  hazard_reg;
    u8  stale;                   /* this instruction read a pending register other than its
                                    fetch's first destination register (an error unless the same
                                    instruction also read that one) */
    u8  stale_reg;
    u32 a[8];                    /* $a0..$a7 (16-bit); $a0 reads 0 */
    u8  c[4];                    /* $c0..$c3: bit 0 Z, 1 S, 2 C, 3 O */
    u32 attr[128];               /* VP: a[] space, 32-bit words */
    u32 out[128];                /* VP: o[] space */
    u8  out_written[128];
    float vary[256];             /* FP: v[] space (value of each interpolant at the pixel) */
    const float *cb[16];         /* c0[]..c15[] as float arrays */
    u32 cb_bytes[16];            /* bound size */
    const struct sh_texture *tex[32];
    int discarded;
    u32 steps;
    u32 max_steps;
    char err[256];
};

void nv50_sim_init(struct nv50_sim *s, int ptype);
/* Execute code (nwords 32-bit words) from word 0 until exit. 0 = ok,
 * -1 = decode / execution error with s->err set. */
int  nv50_sim_exec(struct nv50_sim *s, const u32 *code, u32 nwords);

/*
 * Harness: run a compiled program the way the HAL would set it up (design.md
 * section 1 contract): user c-space built with sh_nv50_build_user_cb from
 * consts (nconst entries), aux c-space from bumpenv, vertex attributes packed
 * per VP_ATTR_EN, interpolants laid out per FP_INTERPOLANT_CTRL and the input
 * order, perspective inputs stored as value / W with position.w = 1 / W;
 * a program reading the position (IR_SEM_POSITION input) gets that slot's
 * inputs[] as window x y z and 1 / w, and W = 1 / its w.
 * inputs / outputs are indexed by IR slot. written[k] = component mask.
 */
struct nv50_sim_io {
    float inputs[32][4];
    const float (*consts)[4];
    u32 nconst;
    float bumpenv[IR_MAX_AUX][4];    /* the aux c-space image source (IR_FILE_BUMPENV layout) */
    const struct sh_texture *tex[16];
    float w;                     /* clip w of the pixel (default 2) */
    int zero_wins;               /* modes, see struct nv50_sim (the HAL runs D3D with zero_wins = 1) */
    int sat_fnz;
    int sfu_libm;
    int mad_rn;
    int minmax_libm;
    u32 tex_weight_bits;         /* see struct nv50_sim */
    int sfu_err;                 /* ignored: the SFU model is bit-exact (kept for old callers) */
    /* results */
    float outputs[32][4];
    u8 written[32];
    int discarded;
    u32 steps;
};
int nv50_sim_run_program(const struct sh_program *p, struct nv50_sim_io *io, char *err, size_t errlen);

#endif /* NV50_SH_SIM_H */
