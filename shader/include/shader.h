/*
 * shader.h - public entry points of the shader compiler.
 *
 * The pipeline has one deliberate seam, the vec4 IR (shader/ir/ir.h):
 *
 *   D3D tokens --sh_parse_tokens--> sh_ir_module --(backend)--> sh_program
 *   FF key     --(ff generators)--> sh_ir_module --(backend)--> sh_program
 *                                        |
 *                                        +--sh_interp_run (tests only)
 *
 * Front ends produce a validated module whose semantics are fully
 * explicit; the backend never looks at D3D tokens or versions. Builds
 * with GCC for the Linux tests and with MinGW into nv50hal.dll; portable
 * C99 subset (CLAUDE.md rule 2).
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

/* Error codes. Every failure fills a struct sh_diag. */
#define SH_OK                 0
#define SH_ERR_NOMEM        (-1)   /* allocation failed */
#define SH_ERR_ARG          (-2)   /* NULL pointer, zero count */
#define SH_ERR_TRUNCATED    (-3)   /* token stream ends inside an instruction or before END */
#define SH_ERR_VERSION      (-4)   /* not a vs/ps version token, or unknown version */
#define SH_ERR_LEVEL        (-5)   /* version above the requested sh_level */
#define SH_ERR_OPCODE       (-6)   /* unknown opcode, or not available in this version */
#define SH_ERR_PARAM        (-7)   /* malformed parameter token, wrong parameter count */
#define SH_ERR_REGISTER     (-8)   /* register type/number not allowed here */
#define SH_ERR_MODIFIER     (-9)   /* source/destination modifier not allowed here */
#define SH_ERR_RULE        (-10)   /* violates a version rule (tex op order, phase, co-issue ...) */
#define SH_ERR_LIMIT       (-11)   /* too many instructions / defs / temps / I/O slots */
#define SH_ERR_UNSUPPORTED (-12)   /* valid input this build does not translate yet */
#define SH_ERR_IR          (-13)   /* IR failed validation (internal error or bad generator) */

struct sh_diag {
    int  code;                 /* SH_OK or SH_ERR_* */
    u32  token;                /* token offset (in u32 units) the error refers to, or ~0 */
    char msg[192];             /* NUL-terminated, human readable */
};

/*
 * Options for the D3D front end. Zero-initialise, then set what you need;
 * sh_parse_opts_init() gives the defaults.
 *
 * ps 1.0-1.3 sample whatever texture is bound to stage N, and their
 * projection is a texture stage state, so the texture types and the
 * projected flags are inputs to the compile (part of the cache key).
 */
struct sh_parse_opts {
    u32   level;               /* enum sh_level: highest shader model accepted */
    u8    ps1_tex_target[8];   /* ps 1.x: enum ir_tex_target bound per stage; 0 = 2D */
    u32   ps1_projected;       /* ps 1.0-1.3: bit N = D3DTTFF_PROJECTED on stage N (tex, texbem) */
    float ps1_max_value;       /* ps 1.x register range; 0 = per version (1.0 for 1.0-1.3, 8.0 for 1.4) */
    u32   vs_max_const;        /* vs float constants available; 0 = 256 */
};

void sh_parse_opts_init(struct sh_parse_opts *o);

/*
 * Front end: D3D bytecode -> IR. tokens[0] is the version token. count is
 * the number of u32 available (the stream must contain an END token within
 * it). On success returns SH_OK and *m is an initialised, validated module
 * the caller frees with ir_module_fini(). On failure *m is left
 * finalised (safe to ir_module_fini again) and diag says why.
 * diag may be NULL; opts may be NULL (defaults).
 */
struct sh_ir_module;
int sh_parse_tokens(const u32 *tokens, u32 count, const struct sh_parse_opts *opts,
                    struct sh_ir_module *m, struct sh_diag *diag);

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

/*
 * Full compile of D3D bytecode: sh_parse_tokens, then the backend. Until
 * the NV50 backend exists this parses, validates and returns
 * SH_ERR_UNSUPPORTED ("backend not implemented").
 */
int sh_compile_tokens(const u32 *tokens, u32 count, enum sh_level level,
                      struct sh_program *out, struct sh_diag *diag);

/*
 * Fixed-function front ends: key (shader/frontend/keys.h, built from the
 * D3D state by ff_build_keys) -> IR. Same contract as sh_parse_tokens: on
 * SH_OK *m is an initialised, validated module (usage computed) the caller
 * frees with ir_module_fini(); on failure *m is finalised and diag says
 * why (SH_ERR_ARG for a malformed key). The programs read the constant
 * layout of shader/frontend/ffconst.h; the semantics they exchange are in
 * shader/frontend/FF.md. diag may be NULL.
 */
struct ffvs_key;
struct ffps_key;
int sh_build_ffvs(const struct ffvs_key *k, struct sh_ir_module *m, struct sh_diag *diag);
int sh_build_ffps(const struct ffps_key *k, struct sh_ir_module *m, struct sh_diag *diag);

/* Fixed-function key -> program: sh_build_ff*, then the backend. Until the
 * NV50 backend exists this builds, validates and returns SH_ERR_UNSUPPORTED. */
int sh_compile_ffvs(const struct ffvs_key *k, struct sh_program *out, struct sh_diag *diag);
int sh_compile_ffps(const struct ffps_key *k, struct sh_program *out, struct sh_diag *diag);

void sh_program_free(struct sh_program *p);

/* Helper used by every stage: fill diag (if not NULL) printf-style; returns code. */
int sh_diag_set(struct sh_diag *diag, int code, u32 token, const char *fmt, ...);

/* The CPU interpreter (test oracle) is declared in shader/interp/interp.h;
 * it is compiled into the Linux harness only. */

#endif /* NV50_SHADER_H */
