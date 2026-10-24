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
 * Where the hardware behaviour is not documented in the references the
 * model makes an explicit assumption; each one is marked "ASSUMPTION" in
 * sim.c and listed in shader/backend/nv50/README.md.
 */
#ifndef NV50_SH_SIM_H
#define NV50_SH_SIM_H

#include "nv50core/types.h"
#include "shader.h"
#include "interp/interp.h"
#include <stddef.h>

enum nv50_sim_ptype { NV50_SIM_VP = 1, NV50_SIM_FP = 4 };   /* g80.c VP / FP */

/* SFU error model: 0 = correctly rounded libm results; +1 / -1 = results
 * pushed by the documented worst-case error in that direction. */
struct nv50_sim {
    int ptype;
    u32 gpr_limit;               /* REG_ALLOC_TEMP: $r >= limit read 0, writes dropped */
    int sfu_err;
    u32 r[128];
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
 * Harness: run a compiled program the way the HAL would set it up (README.md
 * contract): user c-space built with sh_nv50_build_user_cb from consts
 * (nconst entries), aux c-space from bumpenv, vertex attributes packed per
 * VP_ATTR_EN, interpolants laid out per FP_INTERPOLANT_CTRL and the input
 * order, perspective inputs stored as value / W with position.w = 1 / W.
 * inputs / outputs are indexed by IR slot. written[k] = component mask.
 */
struct nv50_sim_io {
    float inputs[32][4];
    const float (*consts)[4];
    u32 nconst;
    float bumpenv[16][4];
    const struct sh_texture *tex[16];
    float w;                     /* clip w of the pixel (default 2) */
    int sfu_err;
    /* results */
    float outputs[32][4];
    u8 written[32];
    int discarded;
    u32 steps;
};
int nv50_sim_run_program(const struct sh_program *p, struct nv50_sim_io *io, char *err, size_t errlen);

#endif /* NV50_SH_SIM_H */
