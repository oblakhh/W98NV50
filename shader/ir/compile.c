/*
 * compile.c - the public compile entry points (shader.h) and diagnostics.
 *
 * The pipeline seam is the IR: sh_parse_tokens (frontend/d3dsm.c) and the
 * fixed-function generators build an sh_ir_module; the NV50 backend turns
 * it into an sh_program. Until the backend lands, the compile entry points
 * stop after the front end with SH_ERR_UNSUPPORTED.
 */
#include "shader.h"
#include "ir/ir.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int sh_diag_set(struct sh_diag *diag, int code, u32 token, const char *fmt, ...)
{
    va_list ap;
    if (!diag) return code;
    diag->code = code;
    diag->token = token;
    va_start(ap, fmt);
    vsnprintf(diag->msg, sizeof diag->msg, fmt, ap);
    va_end(ap);
    return code;
}

int sh_compile_tokens(const u32 *tokens, u32 count, enum sh_level level,
                      struct sh_program *out, struct sh_diag *diag)
{
    struct sh_parse_opts o;
    struct sh_ir_module m;
    int r;
    if (!out) return sh_diag_set(diag, SH_ERR_ARG, ~0u, "no output program");
    memset(out, 0, sizeof *out);
    sh_parse_opts_init(&o);
    o.level = (u32)level;
    r = sh_parse_tokens(tokens, count, &o, &m, diag);
    if (r) return r;
    /* backend hook: sh_nv50_compile(&m, out, diag) once backend/nv50 exists */
    ir_module_fini(&m);
    return sh_diag_set(diag, SH_ERR_UNSUPPORTED, ~0u, "NV50 backend not implemented yet (phase 4)");
}

int sh_compile_ffvs(const struct ffvs_key *k, struct sh_program *out, struct sh_diag *diag)
{
    struct sh_ir_module m;
    int r;
    if (!out) return sh_diag_set(diag, SH_ERR_ARG, ~0u, "no output program");
    memset(out, 0, sizeof *out);
    r = sh_build_ffvs(k, &m, diag);
    if (r) return r;
    /* backend hook: sh_nv50_compile(&m, out, diag) once backend/nv50 exists */
    ir_module_fini(&m);
    return sh_diag_set(diag, SH_ERR_UNSUPPORTED, ~0u, "NV50 backend not implemented yet (phase 4)");
}

int sh_compile_ffps(const struct ffps_key *k, struct sh_program *out, struct sh_diag *diag)
{
    struct sh_ir_module m;
    int r;
    if (!out) return sh_diag_set(diag, SH_ERR_ARG, ~0u, "no output program");
    memset(out, 0, sizeof *out);
    r = sh_build_ffps(k, &m, diag);
    if (r) return r;
    /* backend hook: sh_nv50_compile(&m, out, diag) once backend/nv50 exists */
    ir_module_fini(&m);
    return sh_diag_set(diag, SH_ERR_UNSUPPORTED, ~0u, "NV50 backend not implemented yet (phase 4)");
}

void sh_program_free(struct sh_program *p)
{
    if (!p) return;
    free(p->code);
    p->code = NULL;
    p->code_words = 0;
}
