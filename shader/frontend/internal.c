/* SPDX-License-Identifier: MIT */
/*
 * internal.c - programs the HAL draws for itself, not for Direct3D
 * (shader.h sh_build_internal / sh_compile_internal).
 *
 * SH_INT_POS_VP: the vertex position (attribute 0) straight to the clip
 * position; the HAL draws a quad over the viewport with it.
 *
 * SH_INT_ZCONV16_FP: a 16-bit Z buffer's lock (hal32/d3d/shadow.c
 * zeta_resolve). The HAL binds the Z32_FLOAT depth as texture 0 with
 * unnormalised coordinates and point sampling, and the fragment position
 * (x + 0.5, y + 0.5 on NV50) fetches the pixel's own depth z. The program
 * computes D3D's 16-bit value exactly as the CPU conversion of
 * hal32/d3d/zconv.h does:
 *
 *     f = z * 65535 (rounded), f = f + 0.5 (rounded),
 *     v = floor(min(max(f, 0), 65535))
 *
 * The multiply and the add are separate IR instructions (the backend
 * emits mul and add, each rounded to nearest; the G92's mad would
 * truncate the product, backend/nv50/design.md section 5); max and min return
 * the non-NaN operand, so a NaN gives 0 as maxps does in zconv.h; floor
 * equals zconv.h's truncation for f >= 0; denormal depths are flushed to
 * 0 by the G92 and give 0 on the CPU too (z * 65535 + 0.5 rounds to 0.5).
 * The result goes out as v / 65535 (v times the float nearest 1/65535)
 * into an R16_UNORM target, written by the ROP as round(c * 65535) = v:
 * the value is within 0.008 steps of v, the middle of v's bucket
 * (measured exhaustively on the card, docs/history/hardware-2026-12-13.md 2026-11-13).
 *
 * Portable C99 subset (CLAUDE.md rule 2).
 */
#include "shader.h"
#include "frontend/ffgen.h"

static int build_pos_vp(struct ffg *g)
{
    s32 in = ffg_in(g, IR_SEM_POSITION, 0), out = ffg_out(g, IR_SEM_POSITION, 0);
    ffg_mov(g, ffg_do(out, IR_MASK_XYZW), ffg_i(in));
    return 0;
}

static int build_zconv16_fp(struct ffg *g)
{
    s32 pos = ffg_in(g, IR_SEM_POSITION, 0), oc = ffg_out(g, IR_SEM_COLOR, 0);
    s32 t = ffg_temp(g), v = ffg_temp(g);
    struct ir_inst *in;
    in = ffg_op1(g, IR_OP_TEX, ffg_dt(t, IR_MASK_X), ffg_swz(ffg_i(pos), FFG_X, FFG_Y, FFG_Y, FFG_Y));
    in->sampler = 0;
    in->tex_target = IR_TEX_2D;
    g->m->sampler_target[0] = IR_TEX_2D;
    g->m->sampler_mask |= 1u;
    ffg_op2(g, IR_OP_MUL, ffg_dt(v, IR_MASK_X), ffg_rep(ffg_t(t), FFG_X), ffg_l1(65535.0f));
    ffg_op2(g, IR_OP_ADD, ffg_dt(v, IR_MASK_X), ffg_t(v), ffg_l1(0.5f));
    ffg_op2(g, IR_OP_MAX, ffg_dt(v, IR_MASK_X), ffg_t(v), ffg_l1(0.0f));
    ffg_op2(g, IR_OP_MIN, ffg_dt(v, IR_MASK_X), ffg_t(v), ffg_l1(65535.0f));
    ffg_op1(g, IR_OP_FLR, ffg_dt(v, IR_MASK_X), ffg_t(v));
    ffg_op2(g, IR_OP_MUL, ffg_do(oc, IR_MASK_X), ffg_t(v), ffg_l1(1.0f / 65535.0f));
    return 0;
}

int sh_build_internal(u32 which, struct sh_ir_module *m, struct sh_diag *diag)
{
    struct ffg g;
    int r;
    if (!m || which >= SH_INT_COUNT) return sh_diag_set(diag, SH_ERR_ARG, ~0u, "internal: no program %u", which);
    if (ir_module_init(m, which == SH_INT_POS_VP ? SH_STAGE_VERTEX : SH_STAGE_PIXEL))
        return sh_diag_set(diag, SH_ERR_NOMEM, ~0u, "internal: out of memory");
    m->source = IR_SRC_INTERNAL;
    memset(&g, 0, sizeof g);
    g.m = m;
    if (which == SH_INT_POS_VP) build_pos_vp(&g);
    else build_zconv16_fp(&g);
    if (g.err) {
        ir_module_fini(m);
        return g.err == 1 ? sh_diag_set(diag, SH_ERR_NOMEM, ~0u, "internal: out of memory")
                          : sh_diag_set(diag, SH_ERR_LIMIT, ~0u, "internal: temp or I/O limit");
    }
    ir_compute_usage(m);
    r = ir_validate(m, diag);
    if (r) { ir_module_fini(m); return r; }
    return SH_OK;
}

int sh_compile_internal(u32 which, struct sh_program *out, struct sh_diag *diag)
{
    struct sh_ir_module m;
    int r;
    if (!out) return sh_diag_set(diag, SH_ERR_ARG, ~0u, "no output program");
    memset(out, 0, sizeof *out);
    r = sh_build_internal(which, &m, diag);
    if (r) return r;
    r = sh_nv50_compile(&m, out, diag);
    ir_module_fini(&m);
    return r;
}
