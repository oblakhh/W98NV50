/* SPDX-License-Identifier: MIT */
/*
 * d3dasm.h - a small D3D shader assembler for tests (Linux only).
 *
 * Turns D3D assembly text into a D3D9 token stream. Encodings come from
 * shader/frontend/d3dtok.h, which is checked value-for-value against
 * MinGW's d3d9types.h by shader/tests/test_d3dtok.c; the assembler itself
 * is checked against token streams produced by Microsoft's assembler
 * (quoted in Wine's dlls/d3d8/tests/visual.c) in shader/tests/test_asm.c.
 *
 * Syntax (case-insensitive mnemonics, one statement per line):
 *   vs_1_1 | ps_1_4 | vs.1.1 | ps_2_0 | ps_2_x ...   version, first statement
 *   [+]op[_mod...] dst, src, ...                       '+' = co-issue (ps 1.x)
 *     result modifiers: _sat _x2 _x4 _x8 _d2 _d4 _d8 _pp _centroid
 *     dst: r0.xyz / oPos / oD0 / oT3.xy / a0.x / t1 / oC0 / oDepth ...
 *     src: [-][1-]reg[_bias|_bx2|_x2|_dz|_db|_dw|_da|_abs][.swizzle]
 *          (swizzle may also precede the suffix), c[a0.x + 4], !b0
 *   def c0, 1, 0.5, 0, -1      defi i0, 1, 2, 3, 4      defb b0, true
 *   dcl_position v0 / dcl_texcoord2 v3.xy / dcl_2d s0 / dcl_cube s1
 *   if_gt / break_le / setp_ne        comparisons for ifc / breakc / setp
 *   texldp / texldb                   sm2 texld with project / bias
 * Comments: ';' or '//' to end of line. Directives for robustness tests:
 *   !raw 0x1234 0xffff ...     append raw tokens
 *   !comment N                 append a comment token with N payload words
 *   !noend                     do not append the END token
 *   !len N                     force the length field of the next instruction
 * The END token is appended at the end unless !noend.
 */
#ifndef NV50_D3DASM_H
#define NV50_D3DASM_H

#include "nv50core/types.h"

/* Returns 0 and fills out[0..*nout-1], or -1 with a message in err. */
int d3dasm(const char *text, u32 *out, u32 max, u32 *nout, char *err, u32 errsize);

#endif
