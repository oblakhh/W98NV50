/* SPDX-License-Identifier: MIT */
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
#define SH_ERR_UNSUPPORTED (-12)   /* valid input the compiler does not translate */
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
    /*
     * Epilogues: the fixed-function stages D3D runs after a shader below
     * 3.0 (both part of the program cache key).
     *
     * ps_fog (enum sh_ps_fog): the fog stage after a ps 1.x shader
     * (D3DRS_FOGENABLE). FACTOR blends with the FOG0 input (the FF vertex
     * program's factor, or oFog; a vertex shader writing neither oFog nor
     * oD1 leaves it 0 = fully fogged, as Windows); SPECALPHA with COLOR1.w
     * (a vertex shader with oD1 but no oFog); LINEAR / EXP / EXP2 are
     * D3DRS_FOGTABLEMODE of the fragment depth (the IR_SEM_POSITION pixel
     * input; z or w of the clip position by IR_AUX_FOGSEL). Fog colour and
     * parameters come from the aux c-space (ir.h IR_AUX_FOG*), never from
     * the application's c0-c7.
     *
     * vs_clip_mask: D3DRS_CLIPPLANEENABLE bits with a vertex shader bound:
     * the program writes CLIPDIST k = dp4(oPos, aux[IR_AUX_CLIPPLANE + k])
     * for each set bit; the planes are in clip space, as the application
     * set them (D3D8/9 SetClipPlane with programmable vertex processing;
     * Wine stateblock.c keeps them untransformed with a vs, glsl_shader.c
     * dots them with gl_Position).
     *
     * vs_psize_clamp: nonzero: an oPts the vertex shader writes is
     * clamped to [aux[IR_AUX_PSIZE].x, aux[IR_AUX_PSIZE].y] (D3DRS_
     * POINTSIZE_MIN, D3DRS_POINTSIZE_MAX and the device's MaxPointSize):
     * D3D clamps the point size of both pipelines, a vertex shader's
     * included (D3D9 SDK "Point Sprites"). A shader that writes no oPts
     * is not changed (its points take D3DRS_POINTSIZE, the HAL's
     * POINT_SIZE).
     *
     * ps_dither (enum sh_ps_dither): D3DRS_DITHERENABLE into a 16-bpp
     * target: after the fog stage, r0.rgb gets a 4x4 ordered (Bayer)
     * dither of +-(M + 0.5) / 16 - 0.5 steps of the target's channel
     * (frontend/dither.c), from the fragment position input; NONE adds
     * nothing (32-bpp targets, DITHERENABLE off).
     *
     * ps_dblend (enum sh_ps_dblend), with ps_dither only: the draw is
     * blended, and r0.rgb leaves multiplied by the source factor with the
     * dither on the product. The caller sends the card the factor ONE.
     */
    u32   ps_fog;
    u32   vs_clip_mask;
    u32   vs_psize_clamp;
    u32   ps_dither;
    u32   ps_dblend;
    /*
     * ps_flat: nonzero: D3DRS_SHADEMODE FLAT: a pixel shader's colour
     * inputs (v0, v1; COLOR0 and COLOR1) are flat inputs, the provoking
     * vertex's values (keys.h ffps_key.flat has the reason).
     */
    u32   ps_flat;
    /*
     * ps_a2c: transparency antialiasing's sharpened alpha (core/msaa.h
     * nv50_taa_sharp_*, frontend/a2c.c): after the fog stage and the
     * dither, r0.a = sat((r0.a - c) k + 128/255) with c = (4 ps_a2c_ref -
     * 1) / 1020, ps_a2c_ref the smallest 8-bit alpha the alpha test
     * passes (1..255); k = ps_a2c (1..254), or from the derivatives of
     * r0.a (SH_PS_A2C_DERIV). SH_PS_A2C_NONE adds nothing.
     */
    u32   ps_a2c;
    u32   ps_a2c_ref;
    /*
     * debug: bisecting aids (SH_DEBUG_*), 0 in normal use; part of the
     * cache key like the rest. The HAL sets it from the PsDebug registry
     * value for ps 1.4 programs only (hal32/design.md "PsDebug").
     */
    u32   debug;
};

/*
 * sh_parse_opts.debug. Bits 0-3 (ps 1.x only) replace the colour output
 * by an intermediate, as (r, g, b, 1); the shader's own result stays in
 * the program (added times 0, so every fetch and the instruction order up
 * to its last instruction are those of the real program):
 *   1 r1 at the end            2 r2 at the end          3 r3 at the end
 *   4 r1.xy at the phase marker (0 in b)
 *   5 r0.xy at the phase marker, as 0.5 + 0.5 x (0.5 in b)
 *   6 r0 before the shader's last instruction
 *   7 r4 at the end            8 c0
 * ("at the phase marker" is at the end when there is none.)
 * Bits 4-6 change what the NV50 backend emits, for every program compiled
 * with them.
 */
#define SH_DEBUG_OUT_MASK       0x0000000fu
#define SH_DEBUG_OUT_R1         1u
#define SH_DEBUG_OUT_R2         2u
#define SH_DEBUG_OUT_R3         3u
#define SH_DEBUG_OUT_R1_PHASE   4u
#define SH_DEBUG_OUT_R0_PHASE   5u
#define SH_DEBUG_OUT_R0_BEFORE_LAST 6u
#define SH_DEBUG_OUT_R4         7u
#define SH_DEBUG_OUT_C0         8u
#define SH_DEBUG_TEX_UNALIGNED  0x00000010u  /* texture register blocks at any base register, as before 2026-11-08 */
#define SH_DEBUG_TEX_WAIT       0x00000020u  /* wait for each texture fetch right after it (mov b32 # $rfirst) */
#define SH_DEBUG_TEX_LOD0       0x00000040u  /* every implicit-LOD fetch as texlod with LOD 0 (no derivatives) */
#define SH_DEBUG_COMPILER_MASK  0x0000007fu  /* the bits the compiler reads; the HAL owns the rest */

enum sh_ps_fog {              /* same numbering as keys.h enum ffps_fog */
    SH_PS_FOG_NONE = 0,
    SH_PS_FOG_FACTOR,
    SH_PS_FOG_SPECALPHA,
    SH_PS_FOG_LINEAR,
    SH_PS_FOG_EXP,
    SH_PS_FOG_EXP2
};

#define SH_PS_A2C_NONE  0u     /* sh_parse_opts.ps_a2c, ffps_key.a2c: no remap */
#define SH_PS_A2C_DERIV 255u   /* the width from the alpha's derivatives (= core/msaa.h NV50_TAA_SHARP_DERIV) */

enum sh_ps_dither {           /* same numbering as keys.h enum ffps_dither: the target's channel bits */
    SH_PS_DITHER_NONE = 0,
    SH_PS_DITHER_565,          /* R5G6B5 */
    SH_PS_DITHER_555,          /* X1R5G5B5 / A1R5G5B5 */
    SH_PS_DITHER_444           /* A4R4G4B4 */
};

enum sh_ps_dblend {           /* same numbering as keys.h enum ffps_dblend */
    SH_PS_DBLEND_NONE = 0,     /* the colour itself is dithered */
    SH_PS_DBLEND_SRCALPHA      /* SRCALPHA, INVSRCALPHA: the program multiplies by its alpha */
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

/*
 * NV50 program metadata: what the HAL needs to program the 3D class for a
 * compiled program (modelled on Mesa nv50_program.c / nv50_shader_state.c;
 * method names are those of rnndb's nv50_3d.xml). The constant-buffer
 * layout contract, the I/O conventions and the linkage rules are in
 * shader/backend/nv50/design.md.
 */
#define SH_NV50_INFO_VERSION   3       /* 2: vp_clip_*; 3: aux_count, fragment position input */
#define SH_NV50_MAX_IO         32
#define SH_NV50_SLOT_NONE      0xffu
#define SH_NV50_CB_USER        0u    /* c-space of the float constants c# (both stages) */
#define SH_NV50_CB_AUX         1u    /* c-space of the driver-side constants (IR_FILE_BUMPENV: bump-env, fog
                                      * behind a pixel shader; clip planes behind a vertex shader) */

struct sh_nv50_varying {
    u8 sem, sem_index;         /* enum ir_semantic (shader/ir/ir.h) and index */
    u8 mask;                   /* components present in hardware */
    u8 hw;                     /* VP input: attribute index; VP output: o[] word of the first
                                * component; FP input: interpolant index of the first component;
                                * FP output: result register of .x */
    u8 slot[4];                /* per component: a[]/o[] word, interpolant or register; SLOT_NONE */
    u8 linear;                 /* FP input: interpolated without perspective */
    u8 flat;                   /* FP input: not interpolated */
    u8 ir_slot;                /* slot in the IR module's inputs[] / outputs[] */
    u8 pad;
};

struct sh_nv50_def { u32 index; float v[4]; };   /* def c#: replaces the application value */

struct sh_nv50_info {
    u32 version;               /* SH_NV50_INFO_VERSION */
    u32 ninput, noutput;
    struct sh_nv50_varying in[SH_NV50_MAX_IO];
    struct sh_nv50_varying out[SH_NV50_MAX_IO];
    /* vertex programs */
    u32 vp_attr_en[2];         /* VP_ATTR_EN(0..1): 4 bits per attribute */
    u32 vp_result_count;       /* VP_REG_ALLOC_RESULT: o[] words written */
    u32 vp_psize_slot;         /* o[] word of PSIZE0, SLOT_NONE if not written */
    u32 vp_clip_mask;          /* CLIPDIST planes written (bit k = plane k, k < 8) */
    u8  vp_clip_slot[8];       /* o[] word of CLIPDISTk */
    /* fragment programs */
    u32 fp_interp;             /* FP_INTERPOLANT_CTRL without the OFFSET field (see sh_nv50_link) */
    u32 fp_control;            /* FP_CONTROL */
    u32 fp_ctrl_196c;          /* FP_CTRL_UNK196C */
    u32 fp_result_count;       /* FP_RESULT_COUNT */
    u32 fp_semantic_color;     /* SEMANTIC_COLOR before linkage */
    u32 fp_depth_reg;          /* result register of DEPTH0, SLOT_NONE if not written */
    /* both */
    u32 gpr_count;             /* VP_REG_ALLOC_TEMP / FP_REG_ALLOC_TEMP */
    u32 cb_user, cb_aux;       /* c-space indices used (SH_NV50_CB_*) */
    u32 user_cb_vec4;          /* vec4 entries the user c-space must provide (bound size / 16) */
    u32 const_count;           /* highest absolutely addressed c# + 1 */
    u32 const_rel;             /* reads c# relatively (bind the full constant range) */
    float const_clamp;         /* > 0: clamp every uploaded c# to [-clamp, clamp] (ps 1.x) */
    u32 bumpenv_mask;          /* stages whose bump-env values the aux c-space must hold */
    u32 aux_count;             /* vec4 entries of the aux c-space the program reads (0: not bound) */
    u32 sampler_mask;
    u8  sampler_target[16];    /* enum ir_tex_target per sampler */
    u32 ndef;
    struct sh_nv50_def *defs;  /* owned; freed by sh_program_free */
    u32 instructions;          /* 64-bit instructions in code[] */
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
    struct sh_nv50_info nv50;  /* NV50 3D class state for this program */
};

#define SH_PROGF_DISCARD       (1u << 0)   /* uses texkill */
#define SH_PROGF_WRITES_DEPTH  (1u << 1)
#define SH_PROGF_POINT_SIZE    (1u << 2)
#define SH_PROGF_CLIPDIST      (1u << 3)

/*
 * Full compile of D3D bytecode: sh_parse_tokens (default options at the
 * given level), then the NV50 backend. On success *out holds the code
 * and metadata (free with sh_program_free); on failure *out is zeroed and
 * diag says why. Programs the backend does not translate (control
 * flow, sm3 features) fail with SH_ERR_UNSUPPORTED.
 */
int sh_compile_tokens(const u32 *tokens, u32 count, enum sh_level level,
                      struct sh_program *out, struct sh_diag *diag);

/* Same with explicit front-end options (ps 1.x texture types, projection
 * flags, register range: they are part of the program cache key). */
int sh_compile_tokens_opts(const u32 *tokens, u32 count, const struct sh_parse_opts *opts,
                           struct sh_program *out, struct sh_diag *diag);

/* The NV50 backend on its own: validated IR module -> program. The module
 * is not modified. Used by sh_compile_* and the fixed-function generators.
 * The _dbg form takes the backend's SH_DEBUG_TEX_* bits (others ignored). */
int sh_nv50_compile(const struct sh_ir_module *m, struct sh_program *out, struct sh_diag *diag);
int sh_nv50_compile_dbg(const struct sh_ir_module *m, u32 debug, struct sh_program *out, struct sh_diag *diag);

/*
 * Linkage of a vertex and a fragment program (Mesa nv50_fp_linkage_validate,
 * without geometry programs or stream output): the values for VP_RESULT_MAP_SIZE, VP_RESULT_MAP(0..),
 * FP_INTERPOLANT_CTRL, NOPERSPECTIVE_BITMAP(0..3), SEMANTIC_COLOR and
 * SEMANTIC_PTSZ. Fragment inputs the vertex program does not write read
 * (0, 0, 0, 1) (result map entries 0x40 / 0x41, as Mesa).
 */
struct sh_nv50_linkage {
    u32 result_map_size;       /* VP_RESULT_MAP_SIZE */
    u32 result_map_words;      /* number of VP_RESULT_MAP(i) words used */
    u32 result_map[17];        /* VP_RESULT_MAP(i): 4 entries per word, entry 0 in bits 0-7 */
    u32 fp_interp;             /* FP_INTERPOLANT_CTRL */
    u32 noperspective[4];      /* NOPERSPECTIVE_BITMAP(i) */
    u32 semantic_color;        /* SEMANTIC_COLOR */
    u32 semantic_clip;         /* SEMANTIC_CLIP: (clip distances << 8) | their first map entry (4) */
    u32 semantic_ptsz;         /* SEMANTIC_PTSZ */
    u32 clip_enable;           /* CLIP_DISTANCE_ENABLE: the planes the program writes */
    /* POINT_COORD_REPLACE_MAP(0..7) for D3D point sprites
     * (D3DRS_POINTSPRITEENABLE: every texture coordinate of the point is
     * the sprite coordinate): a nibble per result map entry, entry m in
     * word m / 8 at bits 4 * (m % 8); every component of each TEXCOORD
     * fragment input gets c + 1 (point coordinate s, t, 0, 1), as Mesa
     * nv50_sprite_coords_validate does for the enabled generic inputs.
     * Takes effect only with POINT_SPRITE_ENABLE; all 0 = none replaced. */
    u32 point_coord_map[8];
    /* Two-sided colours: 1 when the vertex program writes back colours
     * (IR_SEM_BCOLOR: OpenGL's two-sided lighting, keys.h FFVS_GLL_TWOSIDE)
     * and the pixel program reads a colour. The result map then holds the
     * back colours and SEMANTIC_COLOR names them (BFC0_ID) apart from the
     * front ones (FFC0_ID); the client sends VERTEX_TWO_SIDE_ENABLE with
     * this value whenever it sends the linkage: a back-facing polygon's
     * pixels then read the back colours as COLOR0 and COLOR1 */
    u32 two_side;
};
int sh_nv50_link(const struct sh_program *vp, const struct sh_program *fp,
                 struct sh_nv50_linkage *out, struct sh_diag *diag);

/*
 * Reference implementation of the constant upload contract
 * (shader/backend/nv50/design.md section 1):
 * builds the user c-space image for program p from the application's
 * float constants (app[0..napp), missing entries read 0): defs replace
 * application values, then const_clamp applies. cb has room for ncb vec4.
 * The aux image (aux[0..IR_MAX_AUX), the IR_FILE_BUMPENV layout of
 * shader/ir/ir.h) holds bump-env stage s at vec4 2s (MAT00 MAT01 MAT10
 * MAT11) and 2s+1 (LSCALE LOFFSET 0 0), the fog values of an epilogue at
 * IR_AUX_FOG*, and for vertex programs the clip planes at IR_AUX_CLIPPLANE;
 * bind it when info.aux_count is not 0, at least aux_count vec4.
 */
void sh_nv50_build_user_cb(const struct sh_program *p, const float (*app)[4], u32 napp,
                           float (*cb)[4], u32 ncb);
void sh_nv50_build_aux_cb(const struct sh_program *p, const float (*aux)[4],
                          float (*cb)[4], u32 ncb);


/*
 * Fixed-function front ends: key (shader/frontend/keys.h, built from the
 * D3D state by ff_build_keys) -> IR. Same contract as sh_parse_tokens: on
 * SH_OK *m is an initialised, validated module (usage computed) the caller
 * frees with ir_module_fini(); on failure *m is finalised and diag says
 * why (SH_ERR_ARG for a malformed key). The programs read the constant
 * layout of shader/frontend/ffconst.h; the semantics they exchange are in
 * shader/frontend/design.md. diag may be NULL.
 */
struct ffvs_key;
struct ffps_key;
int sh_build_ffvs(const struct ffvs_key *k, struct sh_ir_module *m, struct sh_diag *diag);
int sh_build_ffps(const struct ffps_key *k, struct sh_ir_module *m, struct sh_diag *diag);

/* Fixed-function key -> program: sh_build_ff*, then the NV50 backend
 * (sh_nv50_compile). */
int sh_compile_ffvs(const struct ffvs_key *k, struct sh_program *out, struct sh_diag *diag);
int sh_compile_ffps(const struct ffps_key *k, struct sh_program *out, struct sh_diag *diag);

/*
 * Internal programs (frontend/internal.c): what the HAL draws for itself.
 *   SH_INT_POS_VP       vertex: attribute 0 (IR_SEM_POSITION) is the clip position
 *   SH_INT_ZCONV16_FP   pixel: texture 0 (a Z32_FLOAT depth, unnormalised
 *                       coordinates, point sampled) at the fragment position
 *                       to D3D's 16-bit Z, v = floor(clamp(z * 65535 + 0.5,
 *                       0, 65535)) with the multiply and the add each rounded
 *                       (hal32/d3d/zconv.h's rule), written as v / 65535 to
 *                       COLOR0.x for an R16_UNORM target
 * Same contracts as sh_build_ffvs / sh_compile_ffvs.
 */
enum sh_internal { SH_INT_POS_VP = 0, SH_INT_ZCONV16_FP, SH_INT_COUNT };
int sh_build_internal(u32 which, struct sh_ir_module *m, struct sh_diag *diag);
int sh_compile_internal(u32 which, struct sh_program *out, struct sh_diag *diag);

void sh_program_free(struct sh_program *p);

/* Helper used by every stage: fill diag (if not NULL) printf-style; returns code. */
int sh_diag_set(struct sh_diag *diag, int code, u32 token, const char *fmt, ...);

/* The CPU interpreter (test oracle) is declared in shader/interp/interp.h;
 * it is compiled into the Linux harness only. */

#endif /* NV50_SHADER_H */
