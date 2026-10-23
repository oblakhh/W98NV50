/*
 * shader.h - the one public entry point of the shader compiler.
 *
 * Inputs are either D3D shader bytecode (vs_1_1 .. ps_3_0 token streams) or
 * a fixed-function key; output is NV50 machine code plus the linkage
 * information the HAL needs to program the 3D class. Everything in
 * between is the vec4 IR in ir/ir.h. Builds with GCC for the Linux tests
 * and with MinGW into nv50hal.dll; the Open Watcom restriction applies
 * only in that it must stay C99 and allocation-light.
 */
#ifndef NV50_SHADER_H
#define NV50_SHADER_H

#include "nv50core/types.h"

enum sh_stage { SH_STAGE_VERTEX = 0, SH_STAGE_PIXEL = 1 };

enum sh_level {                /* what the caps currently advertise; the front end refuses above it */
    SH_LEVEL_SM1 = 1,
    SH_LEVEL_SM2 = 2,
    SH_LEVEL_SM3 = 3
};

struct sh_program {
    enum sh_stage stage;
    u32 *code;                 /* NV50 instructions, 64-bit each, little endian words */
    u32  code_words;
    u32  gpr_count;            /* registers used, for the 3D class's REG_ALLOC */
    u32  input_map[32];        /* vertex: attribute slot per input; pixel: interpolant per input */
    u32  output_map[32];
    u32  input_count, output_count;
    u32  sampler_mask;         /* which texture units the program reads */
    u32  const_count;          /* float constants referenced */
    u32  flags;                /* SH_PROGF_* */
};

#define SH_PROGF_DISCARD       (1u << 0)   /* uses texkill */
#define SH_PROGF_WRITES_DEPTH  (1u << 1)
#define SH_PROGF_POINT_SIZE    (1u << 2)
#define SH_PROGF_CLIPDIST      (1u << 3)

/* Compile D3D bytecode. tokens[0] is the version token (0xFFFE0101 etc.).
 * Returns 0 and fills *out, or a negative error; *err_msg points at a
 * static string. */
int sh_compile_tokens(const u32 *tokens, u32 count, enum sh_level level,
                      struct sh_program *out, const char **err_msg);

/* Compile a fixed-function key (shader/frontend/keys.h). */
struct ffvs_key;
struct ffps_key;
int sh_compile_ffvs(const struct ffvs_key *k, struct sh_program *out, const char **err_msg);
int sh_compile_ffps(const struct ffps_key *k, struct sh_program *out, const char **err_msg);

void sh_program_free(struct sh_program *p);

/* Test oracle: run the IR of a compiled program on the CPU. Lives in
 * interp/ and is compiled into the Linux harness only. */
struct sh_ir_module;
int sh_interp_run(const struct sh_ir_module *m, const float *inputs, const float *consts,
                  float *outputs);

#endif /* NV50_SHADER_H */
