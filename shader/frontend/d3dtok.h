/* SPDX-License-Identifier: MIT */
/*
 * d3dtok.h - D3D9 shader token encoding constants.
 *
 * Mirrored, value for value, from the MinGW-w64 public header
 * /usr/share/mingw-w64/include/d3d9types.h (sections "D3DSHADER_*",
 * "D3DSIO_*", "D3DSP_*", "D3DSPR_*", "D3DSPSM_*", "D3DSPDM_*", "D3DVS_*",
 * "D3DSTT_*", "D3DDECLUSAGE", "D3DSHADER_COMPARISON"). The names are the
 * MinGW names with the leading "D3D" replaced by "SM_" so this header can
 * coexist with the real one in the HAL.
 *
 * shader/tests/test_d3dtok.c regenerates a C file with one
 * _Static_assert per entry of SM_D3D_CONSTANTS below and compiles it with
 * i686-w64-mingw32-gcc against the real header, so every value here is
 * checked against MinGW on each `make test` (skipped if MinGW is absent).
 *
 * Three facts are not named in d3d9types.h and are documented instead:
 *  - bit 31 is set in every parameter token and clear in instruction
 *    tokens (Wine dlls/wined3d/shader_sm1.c, shader_skip_unrecognized;
 *    visible in every token stream in Wine's dlls/d3d8/tests/visual.c);
 *  - the comparison of ifc/breakc/setp sits in the opcode-specific control
 *    field (D3DSP_OPCODESPECIFICCONTROL_SHIFT, bits 16..23) - the real
 *    DX9 SDK calls it D3DSHADER_COMPARISON_SHIFT, MinGW does not define it;
 *  - the destination shift field (D3DSP_DSTSHIFT, bits 24..27) is a 4-bit
 *    two's complement count: 1 = _x2, 2 = _x4, 3 = _x8, 15 = _d2, 14 = _d4,
 *    13 = _d8 (Wine shader_sm1.c reads it as a raw nibble; the signed
 *    reading is from Wine dlls/wined3d/glsl_shader.c shift_glsl_tab,
 *    which maps 1..3 to 2.0/4.0/8.0 and 13..15 to 0.125/0.25/0.5).
 */
#ifndef NV50_SH_D3DTOK_H
#define NV50_SH_D3DTOK_H

/* X(name-without-D3D-prefix, value) */
#define SM_D3D_CONSTANTS(X) \
    X(SIO_NOP, 0) X(SIO_MOV, 1) X(SIO_ADD, 2) X(SIO_SUB, 3) X(SIO_MAD, 4) X(SIO_MUL, 5) \
    X(SIO_RCP, 6) X(SIO_RSQ, 7) X(SIO_DP3, 8) X(SIO_DP4, 9) X(SIO_MIN, 10) X(SIO_MAX, 11) \
    X(SIO_SLT, 12) X(SIO_SGE, 13) X(SIO_EXP, 14) X(SIO_LOG, 15) X(SIO_LIT, 16) X(SIO_DST, 17) \
    X(SIO_LRP, 18) X(SIO_FRC, 19) X(SIO_M4x4, 20) X(SIO_M4x3, 21) X(SIO_M3x4, 22) \
    X(SIO_M3x3, 23) X(SIO_M3x2, 24) X(SIO_CALL, 25) X(SIO_CALLNZ, 26) X(SIO_LOOP, 27) \
    X(SIO_RET, 28) X(SIO_ENDLOOP, 29) X(SIO_LABEL, 30) X(SIO_DCL, 31) X(SIO_POW, 32) \
    X(SIO_CRS, 33) X(SIO_SGN, 34) X(SIO_ABS, 35) X(SIO_NRM, 36) X(SIO_SINCOS, 37) \
    X(SIO_REP, 38) X(SIO_ENDREP, 39) X(SIO_IF, 40) X(SIO_IFC, 41) X(SIO_ELSE, 42) \
    X(SIO_ENDIF, 43) X(SIO_BREAK, 44) X(SIO_BREAKC, 45) X(SIO_MOVA, 46) X(SIO_DEFB, 47) \
    X(SIO_DEFI, 48) \
    X(SIO_TEXCOORD, 64) X(SIO_TEXKILL, 65) X(SIO_TEX, 66) X(SIO_TEXBEM, 67) X(SIO_TEXBEML, 68) \
    X(SIO_TEXREG2AR, 69) X(SIO_TEXREG2GB, 70) X(SIO_TEXM3x2PAD, 71) X(SIO_TEXM3x2TEX, 72) \
    X(SIO_TEXM3x3PAD, 73) X(SIO_TEXM3x3TEX, 74) X(SIO_TEXM3x3DIFF, 75) X(SIO_TEXM3x3SPEC, 76) \
    X(SIO_TEXM3x3VSPEC, 77) X(SIO_EXPP, 78) X(SIO_LOGP, 79) X(SIO_CND, 80) X(SIO_DEF, 81) \
    X(SIO_TEXREG2RGB, 82) X(SIO_TEXDP3TEX, 83) X(SIO_TEXM3x2DEPTH, 84) X(SIO_TEXDP3, 85) \
    X(SIO_TEXM3x3, 86) X(SIO_TEXDEPTH, 87) X(SIO_CMP, 88) X(SIO_BEM, 89) X(SIO_DP2ADD, 90) \
    X(SIO_DSX, 91) X(SIO_DSY, 92) X(SIO_TEXLDD, 93) X(SIO_SETP, 94) X(SIO_TEXLDL, 95) \
    X(SIO_BREAKP, 96) X(SIO_PHASE, 0xFFFD) X(SIO_COMMENT, 0xFFFE) X(SIO_END, 0xFFFF) \
    \
    X(SI_OPCODE_MASK, 0x0000FFFF) X(SI_INSTLENGTH_MASK, 0x0F000000) X(SI_INSTLENGTH_SHIFT, 24) \
    X(SHADER_INSTRUCTION_PREDICATED, 0x10000000) X(SI_TEXLD_PROJECT, 0x00010000) \
    X(SI_TEXLD_BIAS, 0x00020000) X(SI_COISSUE, 0x40000000) \
    X(SI_COMMENTSIZE_SHIFT, 16) X(SI_COMMENTSIZE_MASK, 0x7FFF0000) \
    X(SP_DCL_USAGE_SHIFT, 0) X(SP_DCL_USAGE_MASK, 0x0000000f) \
    X(SP_DCL_USAGEINDEX_SHIFT, 16) X(SP_DCL_USAGEINDEX_MASK, 0x000f0000) \
    X(SP_OPCODESPECIFICCONTROL_SHIFT, 16) X(SP_OPCODESPECIFICCONTROL_MASK, 0x00ff0000) \
    X(SP_TEXTURETYPE_SHIFT, 27) X(SP_TEXTURETYPE_MASK, 0x78000000) \
    X(STT_UNKNOWN, 0x00000000) X(STT_1D, 0x08000000) X(STT_2D, 0x10000000) \
    X(STT_CUBE, 0x18000000) X(STT_VOLUME, 0x20000000) \
    X(SP_REGNUM_MASK, 0x000007FF) \
    X(SP_WRITEMASK_0, 0x00010000) X(SP_WRITEMASK_1, 0x00020000) X(SP_WRITEMASK_2, 0x00040000) \
    X(SP_WRITEMASK_3, 0x00080000) X(SP_WRITEMASK_ALL, 0x000F0000) \
    X(SP_DSTMOD_SHIFT, 20) X(SP_DSTMOD_MASK, 0x00F00000) \
    X(SPDM_NONE, 0x00000000) X(SPDM_SATURATE, 0x00100000) X(SPDM_PARTIALPRECISION, 0x00200000) \
    X(SPDM_MSAMPCENTROID, 0x00400000) \
    X(SP_DSTSHIFT_SHIFT, 24) X(SP_DSTSHIFT_MASK, 0x0F000000) \
    X(SP_REGTYPE_SHIFT, 28) X(SP_REGTYPE_SHIFT2, 8) X(SP_REGTYPE_MASK, 0x70000000) \
    X(SP_REGTYPE_MASK2, 0x00001800) \
    X(SPR_TEMP, 0) X(SPR_INPUT, 1) X(SPR_CONST, 2) X(SPR_ADDR, 3) X(SPR_TEXTURE, 3) \
    X(SPR_RASTOUT, 4) X(SPR_ATTROUT, 5) X(SPR_TEXCRDOUT, 6) X(SPR_OUTPUT, 6) \
    X(SPR_CONSTINT, 7) X(SPR_COLOROUT, 8) X(SPR_DEPTHOUT, 9) X(SPR_SAMPLER, 10) \
    X(SPR_CONST2, 11) X(SPR_CONST3, 12) X(SPR_CONST4, 13) X(SPR_CONSTBOOL, 14) \
    X(SPR_LOOP, 15) X(SPR_TEMPFLOAT16, 16) X(SPR_MISCTYPE, 17) X(SPR_LABEL, 18) \
    X(SPR_PREDICATE, 19) \
    X(SMO_POSITION, 0) X(SMO_FACE, 1) \
    X(SRO_POSITION, 0) X(SRO_FOG, 1) X(SRO_POINT_SIZE, 2) \
    X(VS_ADDRESSMODE_SHIFT, 13) X(VS_ADDRESSMODE_MASK, 0x00002000) \
    X(VS_ADDRMODE_ABSOLUTE, 0) X(VS_ADDRMODE_RELATIVE, 0x00002000) \
    X(SHADER_ADDRESSMODE_SHIFT, 13) X(SHADER_ADDRESSMODE_MASK, 0x00002000) \
    X(VS_SWIZZLE_SHIFT, 16) X(VS_SWIZZLE_MASK, 0x00FF0000) \
    X(SP_SWIZZLE_SHIFT, 16) X(SP_SWIZZLE_MASK, 0x00FF0000) \
    X(VS_NOSWIZZLE, 0x00E40000) X(SP_NOSWIZZLE, 0x00E40000) \
    X(SP_SRCMOD_SHIFT, 24) X(SP_SRCMOD_MASK, 0x0F000000) \
    X(SPSM_NONE, 0x00000000) X(SPSM_NEG, 0x01000000) X(SPSM_BIAS, 0x02000000) \
    X(SPSM_BIASNEG, 0x03000000) X(SPSM_SIGN, 0x04000000) X(SPSM_SIGNNEG, 0x05000000) \
    X(SPSM_COMP, 0x06000000) X(SPSM_X2, 0x07000000) X(SPSM_X2NEG, 0x08000000) \
    X(SPSM_DZ, 0x09000000) X(SPSM_DW, 0x0A000000) X(SPSM_ABS, 0x0B000000) \
    X(SPSM_ABSNEG, 0x0C000000) X(SPSM_NOT, 0x0D000000) \
    X(DECLUSAGE_POSITION, 0) X(DECLUSAGE_BLENDWEIGHT, 1) X(DECLUSAGE_BLENDINDICES, 2) \
    X(DECLUSAGE_NORMAL, 3) X(DECLUSAGE_PSIZE, 4) X(DECLUSAGE_TEXCOORD, 5) \
    X(DECLUSAGE_TANGENT, 6) X(DECLUSAGE_BINORMAL, 7) X(DECLUSAGE_TESSFACTOR, 8) \
    X(DECLUSAGE_POSITIONT, 9) X(DECLUSAGE_COLOR, 10) X(DECLUSAGE_FOG, 11) \
    X(DECLUSAGE_DEPTH, 12) X(DECLUSAGE_SAMPLE, 13) \
    X(SPC_RESERVED0, 0) X(SPC_GT, 1) X(SPC_EQ, 2) X(SPC_GE, 3) X(SPC_LT, 4) X(SPC_NE, 5) \
    X(SPC_LE, 6) X(SPC_RESERVED1, 7)

#define SM_X_ENUM(n, v) SM_##n = (v),
enum sm_d3d_constant { SM_D3D_CONSTANTS(SM_X_ENUM) SM_D3D_CONSTANTS_END_ = 0 };
#undef SM_X_ENUM

/* Version tokens: D3DPS_VERSION / D3DVS_VERSION in d3d9types.h. */
#define SM_PS_VERSION(major, minor) (0xFFFF0000u | ((u32)(major) << 8) | (u32)(minor))
#define SM_VS_VERSION(major, minor) (0xFFFE0000u | ((u32)(major) << 8) | (u32)(minor))
#define SM_VERSION_MAJOR(v)         (((v) >> 8) & 0xFFu)
#define SM_VERSION_MINOR(v)         ((v) & 0xFFu)
#define SM_COMMENT(size)            ((((u32)(size) << SM_SI_COMMENTSIZE_SHIFT) & SM_SI_COMMENTSIZE_MASK) | SM_SIO_COMMENT)
#define SM_END_TOKEN                0x0000FFFFu    /* D3DVS_END() / D3DPS_END() */

/* Not named in d3d9types.h, see the header comment. */
#define SM_PARAM_TOKEN_BIT          0x80000000u

/* Register type of a parameter token (bits 28..30 plus bits 11..12 as bits 3..4). */
#define SM_REGTYPE(tok) ((((tok) & (u32)SM_SP_REGTYPE_MASK) >> SM_SP_REGTYPE_SHIFT) | \
                         (((tok) & (u32)SM_SP_REGTYPE_MASK2) >> SM_SP_REGTYPE_SHIFT2))

#endif /* NV50_SH_D3DTOK_H */
