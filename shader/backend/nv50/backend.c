/* SPDX-License-Identifier: MIT */
/*
 * backend.c - sh_nv50_compile: validated vec4 IR module -> NV50 program
 * (code + 3D class metadata). Pass order in nv50.h.
 */
#include "backend/nv50/nv50.h"
#include <stdlib.h>
#include <string.h>
#if defined(NV50_HOST_LINUX)
#include <stdio.h>
/* NV50_LIR=1 in the environment prints the LIR after optimisation and RA
 * (Linux test builds only) */
static void debug_lir(const struct nv50_lir *L)
{
    u32 i;
    char buf[256];
    if (!getenv("NV50_LIR")) return;
    for (i = 0; i < L->ninst; i++) {
        const struct nv50_inst *in = &L->insts[i];
        u32 k, n;
        s32 t[8];
        nv50_lir_print_inst(L, in, buf, sizeof buf);
        printf("  %3u  %s   ;", (unsigned)i, buf);
        n = nv50_inst_defs(L, in, t, 8);
        for (k = 0; k < n; k++) printf(" v%d=$r%d", (int)t[k], (int)L->vregs[t[k]].phys);
        n = nv50_inst_uses(L, in, t, 8);
        for (k = 0; k < n; k++) printf(" v%d@$r%d", (int)t[k], (int)L->vregs[t[k]].phys);
        printf("\n");
    }
}
#else
#define debug_lir(L) ((void)0)
#endif

int sh_nv50_compile(const struct sh_ir_module *m, struct sh_program *out, struct sh_diag *diag)
{
    return sh_nv50_compile_dbg(m, 0, out, diag);
}

int sh_nv50_compile_dbg(const struct sh_ir_module *m, u32 debug, struct sh_program *out, struct sh_diag *diag)
{
    struct nv50_io_layout lay;
    struct nv50_lir L;
    u32 gpr = 0, k;
    int r;
    if (!out) return sh_diag_set(diag, SH_ERR_ARG, ~0u, "no output program");
    memset(out, 0, sizeof *out);
    if (!m) return sh_diag_set(diag, SH_ERR_ARG, ~0u, "no module");
    r = ir_validate(m, diag);
    if (r) return r;
    out->stage = (enum sh_stage)m->stage;
    r = nv50_assign_io(m, &out->nv50, &lay, diag);
    if (r) goto fail;
    nv50_lir_init(&L, m->stage);
    L.debug = debug & (SH_DEBUG_TEX_UNALIGNED | SH_DEBUG_TEX_WAIT | SH_DEBUG_TEX_LOD0);
    r = nv50_lower(m, &out->nv50, &lay, &L, diag);
    if (!r) {
        nv50_opt(&L);
        r = nv50_ra(&L, &gpr, diag);
        if (!r) debug_lir(&L);
    }
    if (!r) r = nv50_emit(&L, &out->code, &out->code_words, diag);
    nv50_lir_fini(&L);
    if (r) goto fail;

    if (m->stage == SH_STAGE_PIXEL && gpr < out->nv50.fp_result_count) gpr = out->nv50.fp_result_count;
    out->nv50.gpr_count = gpr;
    out->nv50.instructions = out->code_words / 2;
    out->gpr_count = gpr;
    out->input_count = m->ninput;
    out->output_count = m->noutput;
    for (k = 0; k < 32; k++) { out->input_map[k] = SH_NV50_SLOT_NONE; out->output_map[k] = SH_NV50_SLOT_NONE; }
    for (k = 0; k < out->nv50.ninput; k++) out->input_map[out->nv50.in[k].ir_slot] = out->nv50.in[k].hw;
    for (k = 0; k < out->nv50.noutput; k++) out->output_map[out->nv50.out[k].ir_slot] = out->nv50.out[k].hw;
    out->sampler_mask = m->sampler_mask;
    out->const_count = m->const_count;
    if (m->flags & IR_MODF_KILL) out->flags |= SH_PROGF_DISCARD;
    if (m->flags & IR_MODF_DEPTH_OUT) out->flags |= SH_PROGF_WRITES_DEPTH;
    if (m->stage == SH_STAGE_VERTEX && out->nv50.vp_psize_slot != SH_NV50_SLOT_NONE) out->flags |= SH_PROGF_POINT_SIZE;
    return SH_OK;
fail:
    sh_program_free(out);
    memset(out, 0, sizeof *out);
    return r;
}
