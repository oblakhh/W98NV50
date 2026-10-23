/*
 * d3dsm.c - D3D shader bytecode front end, vs_1_1..vs_3_0, ps_1_1..ps_3_0.
 *
 * Phase 4 (sm1), phase 7 (sm2, sm3). Token format: D3D9 "shader
 * instruction token" encoding, documented in the DirectX 9 DDK and in
 * Wine's dlls/wined3d/shader_sm1.c (MIT-compatible reference for parsing).
 * Version token 0xFFFE0000|major<<8|minor for vertex, 0xFFFF0000|... for pixel.
 */
#include "shader.h"
#include "ir/ir.h"

int sh_compile_tokens(const u32 *tokens, u32 count, enum sh_level level,
                      struct sh_program *out, const char **err_msg)
{
    (void)tokens; (void)count; (void)level; (void)out;
    if (err_msg) *err_msg = "shader compiler not implemented (phase 4)";
    return -1;
}

int sh_compile_ffvs(const struct ffvs_key *k, struct sh_program *out, const char **err_msg)
{
    (void)k; (void)out;
    if (err_msg) *err_msg = "fixed-function vertex generator not implemented (phase 4)";
    return -1;
}

int sh_compile_ffps(const struct ffps_key *k, struct sh_program *out, const char **err_msg)
{
    (void)k; (void)out;
    if (err_msg) *err_msg = "fixed-function pixel generator not implemented (phase 4)";
    return -1;
}

void sh_program_free(struct sh_program *p)
{
    (void)p;
}
