/* SPDX-License-Identifier: MIT */
/*
 * isa.h - NV50 (Tesla, G80..GT21x) instruction encodings used by the
 * backend. Long (64-bit) forms only.
 *
 * Every constant below is taken from a reference, never from memory:
 *
 *   [g80]  ref/envytools/envydis/g80.c - the machine description envydis
 *          and envyas use. Its tables match a 64-bit value whose low 32
 *          bits are word 0 and high 32 bits word 1; bit positions in its
 *          bitfields count the same way (0x20 = word 1 bit 0). Table
 *          names (tabl, tabi, tabc, tabroot, ...) are cited.
 *   [isa]  ref/envytools/docs/hw/graph/tesla/cuda/isa.rst - field layout
 *          of long instructions, predicate condition table.
 *   [mesa] ref/mesa/src/gallium/drivers/nouveau/codegen/nv50_ir_emit_nv50.cpp
 *          - Mesa's working emitter; function names are cited.
 *
 * The encodings come from these sources and run on the GTS 250 (make
 * hw-test, shader/tests/gpu, since 2026-11-03; design.md section 4 has the
 * evidence). Every program the tests emit is disassembled with
 * envydis (make shader-hw-check) and executed by a simulator that decodes
 * with g80.c's field definitions independently of this file
 * (shader/backend/nv50/sim/).
 *
 * Portable C subset (CLAUDE.md rule 2): this header is shared with the
 * MinGW HAL build; no // comments.
 */
#ifndef NV50_SH_ISA_H
#define NV50_SH_ISA_H

#include "nv50core/types.h"

/* ------------------------------------------------------------------ framing
 * [g80] tabroot: word 0 bits 0-1 = 1 is a long normal instruction, then
 * word 1 bits 0-1: 0 plain, 1 "exit", 2 "join", 3 long immediate.
 * Word 0 bits 0-1 = 3 is a long control instruction.
 * [mesa] emitInstruction: "if (insn->join) code[1] |= 0x2; else if
 * (insn->exit) code[1] |= 0x1" agrees with g80.c. NOTE: isa.rst's
 * "Instruction format" table lists 1 = join, 2 = exit, the opposite; we
 * follow g80.c + Mesa (two sources, and envydis prints "exit" for 1).
 */
#define NV50_W0_LONG          0x00000001u
#define NV50_W0_CONTROL       0x00000003u
#define NV50_W1_EXIT          0x00000001u
#define NV50_W1_IMM           0x00000003u

/* Register fields of long normal instructions ([isa] "long normal";
 * [g80] ldst_bf {2,7}, lsrc_bf {9,7}, lsrc2_bf {0x10,7}, lsrc3_bf {0x2e,7}). */
#define NV50_DST(r)           (((u32)(r) & 0x7fu) << 2)
#define NV50_SRC1(r)          (((u32)(r) & 0x7fu) << 9)
#define NV50_SRC2(r)          (((u32)(r) & 0x7fu) << 16)
#define NV50_W1_SRC3(r)       (((u32)(r) & 0x7fu) << 14)

/* "No destination": [g80] tablldst entry { 0x00000008000001fc, ..., DISCARD }
 * = destination field 127 with the destination type bit (0x23 = word 1
 * bit 3). [mesa] setDst for flags-only results: code[0] |= (127 << 2) | 1;
 * code[1] |= 8. */
#define NV50_W0_DST_BUCKET    (0x7fu << 2)
#define NV50_W1_DST_TYPE      0x00000008u

/* Predicate: [isa] word 1 bits 7-11 condition, bits 12-13 $c register;
 * [g80] tabp masks 0x00000f8000000000, cond_bf {0x2c,2}.
 * [mesa] emitFlagsRd writes 0x0780 (condition 0xf, "always") when an
 * instruction is not predicated. */
#define NV50_W1_PRED(cc, c)   ((((u32)(cc) & 0x1fu) << 7) | (((u32)(c) & 3u) << 12))
#define NV50_W1_PRED_ALWAYS   0x00000780u

/* $c destination: [isa] word 1 bits 4-5 register, bit 6 enable;
 * [g80] cdst_bf {0x24,2}, mcdst F1(0x26); [mesa] emitFlagsWr. */
#define NV50_W1_CDST(c)       (0x40u | (((u32)(c) & 3u) << 4))

/* Address register for memory operands: [g80] lareg_bf {0x1a,2, 0x22,1}
 * (word 0 bits 26-27 low, word 1 bit 2 high); [mesa] setARegBits. $a0
 * reads as zero ([g80] areg_sr; [isa] "$a0, which is always equal to 0"). */
#define NV50_W0_AREG(a)       ((((u32)(a)) & 3u) << 26)
#define NV50_W1_AREG(a)       (((u32)(a)) & 4u)

/* Predicate conditions: [isa] "Predicates" table; [g80] tabp. The same
 * encodings are used by the fset comparison field ([g80] tabsetf,
 * word 1 bits 14-17) for 0x0..0xf. */
enum nv50_cc {
    NV50_CC_NEVER  = 0x00,
    NV50_CC_L      = 0x01,     /* less (ordered) */
    NV50_CC_E      = 0x02,     /* equal */
    NV50_CC_LE     = 0x03,
    NV50_CC_G      = 0x04,
    NV50_CC_LG     = 0x05,     /* "ne" in Mesa (CC_NE -> 0x5) */
    NV50_CC_GE     = 0x06,
    NV50_CC_ALWAYS = 0x0f
};

/* ------------------------------------------------------------ opcodes
 * Word 0 bits 28-31 primary opcode, word 1 bits 29-31 secondary ([isa]).
 * Each pair below is the matching value of a [g80] tabl / tabi / tabc
 * entry; the other bits are filled by the emitter (emit.c).
 */

/* mov b32 $r, $r: [g80] tabl { 0x0400000010000000, 0xe4000000f0000000,
 * lane, mov, lsfu, b32, LLDST, lsw }; [mesa] emitMOV (long): code[0] =
 * 0x10000001, code[1] = 0x04000000 | lanes << 14. The lane mask (word 1
 * bits 14-17, [g80] tablane) is 0xf = all lanes. */
#define NV50_MOV_W0           0x10000001u
#define NV50_MOV_W1           0x0403c000u

/* mov b32 $r, imm32: [g80] tabi { 0x10008000, 0xf0008000, mov, b32, LDST,
 * IMM } with IMM = immbf { 0x10,6, 0x22,26 } (word 0 bits 16-21 low 6
 * bits, word 1 bits 2-27 high 26 bits); [mesa] emitMOV (FILE_IMMEDIATE) +
 * setImmediate. Long immediate instructions carry no predicate. */
#define NV50_MOVI_W0          0x10008001u

/* ld b32 $r, c<n>[$a + off]: [g80] tabl { 0x2000000010000000,
 * 0xe0000000f0000000, ld, csldreg, fcon } with csldreg F(0x3a) = 32-bit
 * destination (word 1 bit 26), fcon b32 = word 1 bits 14-15 = 3,
 * FCONST32 = fcmem32 { offset {9,14} words, $a lareg, space lcmem_idx
 * {0x36,4} = word 1 bits 22-25 }; [mesa] emitLOAD (FILE_MEMORY_CONST):
 * code[1] = 0x20000000 | fileIndex << 22 | 0x04000000 | 0xc000. */
#define NV50_LDC_W0           0x10000001u
#define NV50_LDC_W1           0x2400c000u
#define NV50_LDC_W1_CB(n)     (((u32)(n) & 0xfu) << 22)
#define NV50_LDC_OFF_MAX      0x3fffu      /* 14-bit word offset */

/* mov b32 $r, a[off] (vertex attribute): [g80] tabl mov b32 with lsw ->
 * tablsw { 0x0020000000000000 (word 1 bit 21), ... } -> tabrealls LATTR
 * (VP|GP) = lamem { {9,7} words }; [mesa] emitLOAD (FILE_SHADER_INPUT):
 * code[0] = 0x10000001, code[1] = 0x00200000 | lanes << 14 | 0x04000000. */
#define NV50_LDA_W0           0x10000001u
#define NV50_LDA_W1           0x0423c000u
#define NV50_LDA_OFF_MAX      0x7fu        /* 7-bit word offset */

/* st b32 o[off], $r: [g80] tabl { 0x80c0000000000000, 0xe0c00000f0000000,
 * st, b32, FOUT32, LSRC3 } FOUT32 = fomem32 { {9,14} words };
 * [mesa] emitSTORE (FILE_SHADER_OUTPUT): code[0] = 1 | (offset >> 2) << 9,
 * code[1] = 0x80c00000, source in the src3 field (32 + 14). */
#define NV50_STO_W0           0x00000001u
#define NV50_STO_W1           0x80c00000u

/* interp $r, v[off] [, $r]: [g80] tabl group 8:
 *   { 0x0000000080000000, 0x00070000f0000000, interp LDST LVAR }        linear
 *   { 0x0002000080000000, ..., interp LDST LVAR m1neg LSRC }            perspective
 *   { 0x0004000080000000, ..., interp LDST flat LVAR }                  flat
 * LVAR = lvmem { offset {0x10,8} words, $a lareg }; mode in word 1 bits
 * 16-18. [mesa] emitINTERP: long form code[1] = mode bits, perspective
 * multiplies by src (OP_PINTERP with src1 = rcp(interp(position.w)),
 * nv50_ir_from_nir.cpp Converter::run "fp.position"). */
#define NV50_INTERP_W0        0x80000001u
#define NV50_INTERP_W1_LINEAR 0x00000000u
#define NV50_INTERP_W1_PERSP  0x00020000u
#define NV50_INTERP_W1_FLAT   0x00040000u
#define NV50_INTERP_OFF_MAX   0xffu        /* 8-bit word offset */

/* add [sat] f32 $r, [-]$r, [-]$r: [g80] tabl { 0x00000000b0000000,
 * 0xc0000000f0000000, add, o0sat, af32r, f32, MCDST, LLDST, m1neg, lsw,
 * m2neg, lc3w } - second source in the src3 field, neg1 word 1 bit 26
 * (m1neg 0x3a), neg2 bit 27 (m2neg 0x3b), sat bit 29 (o0sat 0x3d);
 * [mesa] emitFADD (encSize 8) + emitForm_ADD. No abs modifier. */
#define NV50_FADD_W0          0xb0000001u
#define NV50_FADD_W1          0x00000000u
#define NV50_W1_NEG1          0x04000000u
#define NV50_W1_NEG2          0x08000000u
#define NV50_W1_SAT_ADD       0x20000000u

/* mul f32 $r, [-]$r, $r: [g80] tabl { 0x00000000c0000000,
 * 0xe0000000f0000000, mul, s36satg200, mf32r, f32, MCDST, LLDST, m1neg,
 * lsw, m2neg, lc2w }. Saturate exists only from G200 (F_SM12) - not on
 * G92, so the lowering saturates mul results separately. [mesa] emitFMUL:
 * combined negation in word 1 bit 27. */
#define NV50_FMUL_W0          0xc0000001u
#define NV50_FMUL_W1          0x00000000u

/* quadop f32 <op0> <op1> <op2> <op3> $r, <lane> $r, $r: [g80] tabl
 * { 0x80000000c0000000, 0xe0000000f0000000, quadop, f32, qop0..qop3,
 * MCDST, LLDST, qs1, LSRC, LSRC3 } (line 1417). The intra-quad
 * exchange ([envytools] tesla/cuda misc.rst "quadop"): SRC1 is taken
 * from lane qs1 of the quad (word 0 bits 16-18: l0..l3, or in a pixel
 * program dx = this lane ^ 1, dy = this lane ^ 2), then op<this lane> on
 * it and SRC2 (add, subr = SRC2 - SRC1, sub = SRC1 - SRC2, mov2 = SRC2):
 * op0 word 1 bits 26-27, op1 bits 24-25, op2 bits 22-23, op3 word 0
 * bits 20-21. [mesa] emitQUADOP: code[0] = 0xc0000000 | lane << 16 |
 * (quOp & 3) << 20, code[1] = 0x80000000 | (quOp & 0xfc) << 20, then
 * emitForm_ADD (SRC1 and SRC2 the same register for a derivative);
 * OP_DFDX lane 4 (dx), quOp 0x99, OP_DFDY lane 5 (dy), quOp 0xa5: every
 * lane gets v(lane 1) - v(lane 0) or v(lane 3) - v(lane 2) across x, and
 * v(lane 2 or 3) - v(lane 0 or 1) across y. */
#define NV50_QUADOP_W0        0xc0000001u
#define NV50_QUADOP_W1        0x80000000u
#define NV50_QUAD_DX          4u           /* qs1: this lane ^ 1 */
#define NV50_QUAD_DY          5u           /* qs1: this lane ^ 2 */
#define NV50_QUADOP_DFDX      0x99u        /* sub, subr, sub, subr */
#define NV50_QUADOP_DFDY      0xa5u        /* sub, sub, subr, subr */
#define NV50_QUADOP_W0_OPS(q) (((u32)(q) & 3u) << 20)
#define NV50_QUADOP_W1_OPS(q) (((u32)(q) & 0xfcu) << 20)

/* mad: add [sat] f32 $r, [-](mul $r, $r), [-]$r: [g80] tabl
 * { 0x00000000e0000000, 0xc0000000f0000000, add, o0sat, f32, MCDST,
 * LLDST, m1neg, (mul lsw lc2w), m2neg, lc3w }; [mesa] emitFMAD: neg_mul
 * bit 26, neg_add bit 27, sat bit 29. Not fused: "multiply, round, add,
 * round" ([g80] comment). */
#define NV50_FMAD_W0          0xe0000001u
#define NV50_FMAD_W1          0x00000000u

/* min/max f32: [g80] tabl { 0x80000000b0000000 max / 0xa0000000b0000000
 * min, 0xe0000000f0000000, ..., lfm1 (m1neg 0x3a, s36abs 0x34), lsw,
 * lfm2 (m2neg 0x3b, s35abs 0x33), lc2w }; [mesa] emitMINMAX: abs0 bit 20,
 * neg0 bit 26, abs1 bit 19, neg1 bit 27. */
#define NV50_FMAX_W0          0xb0000001u
#define NV50_FMAX_W1          0x80000000u
#define NV50_FMIN_W1          0xa0000000u
#define NV50_W1_ABS1          0x00100000u
#define NV50_W1_ABS2          0x00080000u

/* set f32: [g80] tabl { 0x60000000b0000000, 0xe0000000f0000000, set,
 * MCDST, LLDST, setf, f32, lfm1, lsw, lfm2, lc2w } with tabsetf at word 1
 * bits 14-17; [mesa] emitSET (TYPE_F32: code[0] 0xb0000000, code[1]
 * 0x60000000, condition at 32 + 14). Result 0xffffffff / 0. */
#define NV50_FSET_W0          0xb0000001u
#define NV50_FSET_W1          0x60000000u
#define NV50_FSET_W1_CC(cc)   (((u32)(cc) & 0xfu) << 14)

/* presin / preex2 f32: [g80] tabl { 0xc0000000b0000000 presin,
 * 0xc0004000b0000000 preex2, 0xe0004000f0000000, ..., lfm1, lsw };
 * [mesa] emitPreOp. */
#define NV50_PRE_W0           0xb0000001u
#define NV50_PRESIN_W1        0xc0000000u
#define NV50_PREEX2_W1        0xc0004000u

/* SFU: [g80] tabl group 9 (0xe0000000f0000000 mask): rcp 0x00000000,
 * rsqrt 0x40000000, lg2 0x60000000, sin 0x80000000, cos 0xa0000000, ex2
 * 0xc0000000 (word 1); rcp/rsqrt/lg2 take lfm1 (neg bit 26, abs bit 20),
 * sin/cos none, ex2 m2sat (bit 27). [mesa] emitSFnOp: code[1] = subOp << 29,
 * subOps rcp 0, rsq 2, lg2 3, sin 4, cos 5, ex2 6. sin/cos/ex2 need the
 * presin/preex2 pre-op ([g80] section 2 notes; [mesa] NV50LoweringPreSSA
 * visit OP_EX2 inserts OP_PREEX2). */
#define NV50_SFU_W0           0x90000001u
#define NV50_RCP_W1           0x00000000u
#define NV50_RSQ_W1           0x40000000u
#define NV50_LG2_W1           0x60000000u
#define NV50_SIN_W1           0x80000000u
#define NV50_COS_W1           0xa0000000u
#define NV50_EX2_W1           0xc0000000u
#define NV50_W1_SAT_EX2       0x08000000u

/* cvt: [g80] tabl group a; modifiers tabcvtmod (o0neg = word 1 bit 29,
 * s36abs = bit 20), s35sat = bit 19; order "abs, neg, convert+round, sat"
 * ([g80] section 2). Rounding: tabcvtrnd / tabcvtrint at word 1 bits
 * 17-18 (0 rn/rni, 1 rm/rmi, 2 rp/rpi, 3 rz/rzi). [mesa] emitCVT +
 * roundMode_CVT (ROUND_M = 0x00020000, ROUND_MI = 0x08020000).
 *   f32 <- f32           { 0xc4004000a0000000, 0xcc404000f0000000 }
 *   f32 <- f32 integral  { 0xcc004000a0000000, ... cvtrint }  (floor = rmi)
 *   s32 <- f32           { 0x8c004000a0000000, ... cvtrint }  (rmi = floor)
 *   f32 <- u32/s32       { 0x44000000a0000000, 0xc4400000f0000000, ...
 *                          cvtrnd, f32, ..., cvtiisrc } with tabcvtiisrc
 *                          u32 0x0000400000000000, s32 0x0001400000000000.
 * Mesa's code[1] tables give the same words (F32<-F32 0xc4004000,
 * S32<-F32 0x8c004000, F32<-U32 0x44004000, F32<-S32 0x44014000). */
#define NV50_CVT_W0           0xa0000001u
#define NV50_CVT_F32_F32      0xc4004000u
#define NV50_CVT_F32_F32_INT  0xcc004000u
#define NV50_CVT_S32_F32      0x8c004000u
#define NV50_CVT_F32_U32      0x44004000u
#define NV50_CVT_F32_S32      0x44014000u
#define NV50_CVT_RM           0x00020000u
#define NV50_W1_CVT_NEG       0x20000000u
#define NV50_W1_CVT_ABS       0x00100000u
#define NV50_W1_CVT_SAT       0x00080000u

/* and / or / xor b32 $r, $r, $r: [g80] tabl { 0x04000000d0000000,
 * 0xe4000000f0000000, logop, b32, MCDST, LLDST, s32not, lsw, s33not, lc2w }
 * with tablogop at word 1 bits 14-15 (and 0, or 1, xor 2); [mesa]
 * emitLogicOp (register form): code[1] = op << 14 | 0x04000000. */
#define NV50_LOGOP_W0         0xd0000001u
#define NV50_LOGOP_W1         0x04000000u
#define NV50_LOGOP_AND        0u
#define NV50_LOGOP_OR         1u

/* shr u32 $r, $r, imm: [g80] tabl { 0xe400000030000000, 0xe4000000f0000000,
 * shr, lm2us32 (u32 = word 1 bit 27 clear), MCDST, LLDST, lsw, shcnt }
 * with shcnt F(0x34 = word 1 bit 20) selecting SHCNT {0x10,7};
 * [mesa] emitShift (immediate): code[0] = 0x30000001 | cnt << 16,
 * code[1] = 0xe0000000 | 0x04000000 | 1 << 20. */
#define NV50_SHR_W0           0x30000001u
#define NV50_SHR_W1           0xe4100000u

/* shl $a, $r, imm: [g80] tabl { 0xc000000000000000, 0xe0000000f0000000,
 * shl, ADST (adst_bf {2,3}), lsw, HSHCNT ({0x10,4}) }; [mesa] emitARL:
 * code[0] = 1 | shl << 16 | (id + 1) << 2, code[1] = 0xc0000000. */
#define NV50_ARL_W0           0x00000001u
#define NV50_ARL_W1           0xc0000000u

/* texauto / texbias / texlod: [g80] tabl group f:
 *   { 0x00000000f0000000, 0xf0000000f9000000, texauto, texf, LTDST, TEX, SAMP, LTSRC, toff }
 *   { 0x00000000f8000000, ..., texauto cube ... }   (word 0 bit 27)
 *   { 0x20000000f0000000, 0xf0000000f8000000, texbias ... }
 *   { 0x40000000f0000000, 0xf0000000f8000000, texlod ... }
 * LTDST = 4 registers from the destination field with mask ltdst_mask
 * {0x19,2, 0x2e,2} (word 0 bits 25-26, word 1 bits 14-15), results packed
 * for set bits (core-dis.c atomvec_d); LTSRC = tsrc_cnt {0x16,2}+1 registers
 * starting at the same destination field; TEX tex_bf {9,8}; SAMP samp_bf
 * {0x11,5}. [mesa] emitTEX: code[0] = 0xf0000001 | r << 9 | s << 17 |
 * (argc - 1) << 22 | cube 0x08000000 | (mask & 3) << 25; code[1] |=
 * (mask & 0xc) << 12; TXB 0x20000000, TXL 0x40000000 (bias / lod is the
 * last argument). */
#define NV50_TEX_W0           0xf0000001u
#define NV50_TEX_W0_CUBE      0x08000000u
#define NV50_TEX_W1_AUTO      0x00000000u
#define NV50_TEX_W1_BIAS      0x20000000u
#define NV50_TEX_W1_LOD       0x40000000u

/* nop: [g80] tabl { 0xe0000000f0000000, 0xe0000004f0000000, nop };
 * [mesa] emitNOP: 0xf0000001 0xe0000000 (OP_EXIT = nop + exit bit). We
 * add the "always" predicate: Mesa leaves the field 0 ("never"), which
 * envydis prints as "exit (never) nop"; whether a never-predicated
 * instruction still performs the attached exit is not documented, and
 * "always" is correct either way. */
#define NV50_NOP_W0           0xf0000001u
#define NV50_NOP_W1           0xe0000000u

/* discard (long control): [g80] tabc { 0x0000000000000000,
 * 0x00000000f0000000, p, discard } (FP only); [mesa] emitFlow(insn, 0x0):
 * code[0] = 0x00000003, predicate via emitFlagsRd. */
#define NV50_DISCARD_W0       0x00000003u

#endif /* NV50_SH_ISA_H */
