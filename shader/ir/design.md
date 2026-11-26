# Shader IR, version 1: the contract

This document defines the vec4 intermediate representation of the shader
compiler: the interface between the front ends (D3D bytecode in
`frontend/d3dsm.c`, the fixed-function generators in `frontend/ffvs.c` and
`ffps.c`, the driver's own programs in `frontend/internal.c`) and the
consumers (the NV50 backend in `backend/nv50/`, the CPU interpreter in
`interp/`). It is written for whoever changes a front end, the backend or
the interpreter. Layout: `ir.h`. Meaning: this file. Executable
definition: `interp/interp.c`: if this file and the interpreter disagree,
one of them has a bug; fix both. The overview of the compiler is
`shader/README.md`; the backend's side of the contract is
`shader/backend/nv50/design.md`, the fixed-function generators' is
`shader/frontend/design.md`.

The IR can express shader models 2 and 3 (control flow, predicates,
integer and boolean constants, derivatives, explicit-LOD texturing);
nothing the driver feeds it produces them: the D3D front end
accepts shader model 1 for the HAL (`SH_LEVEL_SM1`), and the backend
rejects the rest with `SH_ERR_UNSUPPORTED` (backend design.md section 7).

Contents: 1. Pipeline boundary; 2. Module; 3. Register files; 4. Source
operands; 5. Destination and result; 6. Opcodes; 7. What the backend must
still do; 8. What the D3D front end lowers; 9. Numerics:
implementation-defined cases; 10. ps 1.x numbers the HAL must agree with;
11. Printed form; 12. For the fixed-function generators; 13. Stability;
14. Sources and interpretations.

Everything a D3D shader means is explicit in the IR. The backend never sees
D3D tokens, versions or quirks: no "if ps_1_1 then clamp", no co-issue, no
`cnd` special case. Everything below the line "what the backend must still
do" is the backend's job, everything above it has already been done.

## 1. Pipeline boundary

```
sh_parse_tokens(tokens, count, opts, &module, &diag)   frontend/d3dsm.c
    -> struct sh_ir_module, validated (ir_validate), usage computed
sh_build_ffvs / sh_build_ffps(key, &module, &diag)     frontend/ffvs.c, ffps.c (design.md there)
    -> struct sh_ir_module, validated, usage computed
backend:   sh_nv50_compile(module) -> struct sh_program  backend/nv50 (design.md there)
oracle:    sh_interp_run(&module, &io, &diag)          interp/ (Linux only)
```

* `sh_parse_tokens` returns `SH_OK` and an initialised module the caller
  frees with `ir_module_fini`, or an `SH_ERR_*` code with a message in
  `struct sh_diag` (token offset + text). It never crashes on garbage
  (`tests/test_robust.c`).
* `sh_compile_tokens[_opts]` = parse + `sh_nv50_compile`;
  `sh_compile_ffvs/ffps` = fixed-function generator + `sh_nv50_compile`
  (`ir/compile.c`). Programs the backend does not translate (control
  flow and the other sm2/sm3 parts of the IR) fail with
  `SH_ERR_UNSUPPORTED`.
* Every front end must finish with `ir_compute_usage(m)` and
  `ir_validate(m, diag)`.
* The D3D front end is not a validator. It rejects what it cannot give a
  defined meaning (unknown opcodes and versions, out-of-range registers,
  modifiers outside their version, broken texm sequences, co-issue that is
  not one colour + one alpha op, ...) and relies on the D3D runtime's
  shader validator for the remaining rules, which it accepts with the
  obvious meaning: any source swizzle in ps 1.x (D3D allows only a few,
  e.g. `.b`/`.a` replicate in 1.0-1.3), any `texcrd` mask (including
  `.a`), `texcoord` followed by `tex` on the same `t#`, a `t#` written
  twice, a `cnd` selector other than `r0.a` in 1.0-1.3 (position 0 of its
  swizzle is used), `def` after code, and no instruction-slot limits
  (only a cap of 4096 instructions).
* `struct sh_parse_opts` carries the compile-time state D3D takes from
  outside the shader: the accepted shader level, the texture type bound to
  each ps 1.x stage, the ps 1.0-1.3 `D3DTTFF_PROJECTED` flags, the ps 1.x
  register range, the vs constant count, the epilogues (`ps_fog`,
  `ps_dither`, `ps_flat`, `vs_clip_mask`, `vs_psize_clamp`) and the
  bisecting bits (`debug`); `shader.h` documents each field. These
  belong in the program cache key next to the token hash.

## 2. Module

| Field | Meaning |
| --- | --- |
| `stage` | 0 vertex, 1 pixel (`enum sh_stage`) |
| `source`, `version_major/minor` | where the IR came from; informational only |
| `insts[0..ninst)` | the program, executed in order (structured control flow) |
| `ntemp` | every `IR_FILE_TEMP` index is `< ntemp`; temps may be sparse |
| `inputs[0..ninput)`, `outputs[0..noutput)` | I/O slot table: semantic (`usage`, `usage_index`), `mask` of components read/written, flags, and the D3D register it came from (diagnostics). **Slot numbers are arbitrary; link by semantic.** |
| `sampler_target[s]`, `sampler_mask` | texture target per sampler; every texture op on sampler `s` uses exactly `sampler_target[s]` |
| `bumpenv_mask` | stages whose `IR_FILE_BUMPENV` bump-env constants are read |
| `aux_count` | highest `IR_FILE_BUMPENV` index read + 1 (the aux c-space to bind; 0 = none) |
| `const_count` | highest absolutely addressed `c#` + 1 (incl. defs) |
| `const_rel_range` | set by the front end, kept by `ir_compute_usage`: relative `c#` reads stay below it; 0 = 256 (D3D). The backend binds `max(range, const_count)` vec4 for relative modules (FF indexed blending: 2168) |
| `const_clamp` | > 0: every read of `IR_FILE_CONST` is clamped to `[-const_clamp, const_clamp]` (ps 1.x: 1.0). The HAL clamps on upload; `fdefs` are already clamped. |
| `fdefs`, `idefs`, `bdefs` | `def`/`defi`/`defb`: these values replace the application's constant for this shader, for absolute **and relative** reads |
| `flags` | `IR_MODF_KILL`, `_DEPTH_OUT`, `_CONST_REL`, `_FLOW`, `_DERIV` (= contains `DSX`/`DSY`) |

Semantics (`enum ir_semantic`) use the `D3DDECLUSAGE` values 0..13 plus
`IR_SEM_GENERIC` (a DX8 `vs_1_1` input without `dcl`: `usage_index` is the
`v#` number and the HAL maps it through the DX8 vertex declaration),
`IR_SEM_VPOS`, `IR_SEM_VFACE`, `IR_SEM_CLIPDIST` (vertex output: user clip
distance k, scalar). A pixel-program **input** `POSITION0` is the fragment
position as `gl_FragCoord`: `.xy` window pixels, `.z` window depth (after
the viewport's depth range), `.w` = 1 / clip w; the fog stage behind a
vertex shader reads `.z` / `.w` (`frontend/fog.c`). Outputs flagged
`IR_IOF_SCALAR` (FOG, PSIZE, DEPTH, CLIPDIST) use `.x` only.

What the D3D front end produces:

| D3D | IR slot semantic |
| --- | --- |
| vs `v#` with `dcl_usageN` / without dcl | usage N / `GENERIC v#` |
| vs `oPos`, `oD0-1`, `oT0-7`, `oFog`, `oPts` | `POSITION0`, `COLOR0-1`, `TEXCOORD0-7`, `FOG0`, `PSIZE0` |
| ps 1.x `v0-1`, `t#` (coordinates) | `COLOR0-1`, `TEXCOORD#` |
| ps 1.x final `r0`, depth from `texdepth`/`texm3x2depth` | `COLOR0`, `DEPTH0` |

## 3. Register files

| File | Printed | Type | Read | Written | Notes |
| --- | --- | --- | --- | --- | --- |
| `TEMP` | `r#` | float4 | yes | yes | D3D `r#` keep their number; ps 1.0-1.3 `t#` are temps 8..15; front-end helpers from 12 (vs) / 16 (ps) up |
| `INPUT` | `in#` | float4 | yes (rel by aL in sm3) | no | slot in `inputs[]` |
| `OUTPUT` | `out#` | float4 | no | yes | slot in `outputs[]` |
| `CONST` | `c#` | float4 | yes, rel by a0/aL | no | defs override; `const_clamp`; out-of-range relative reads give 0 (§9) |
| `CONST_INT` | `i#` | int4 | REP/LOOP only | no | |
| `CONST_BOOL` | `b#` | bool | IF/CALLNZ only | no | |
| `IMM` | `l(x, y, z, w)` | float4 | yes | no | literal in the operand; may appear in **any** float source position |
| `ADDR` | `a0` | int4 | only as `rel` | MOVA only | sm1 uses `.x` |
| `LOOP` | `aL` | int | only as `rel` | LOOP only | |
| `PRED` | `p0` | bool4 | IF/CALLNZ/`pred` | SETP only | |
| `BUMPENV` | `be#` | float4 | yes | no | driver-side constants, index < `IR_MAX_AUX` (24), never clamped. Pixel: `be(2s)` = (BUMPENVMAT00, 01, 10, 11) of stage s, `be(2s+1)` = (LSCALE, LOFFSET, 0, 0); `be16..18` the fog stage behind a shader (`IR_AUX_FOGCOLOR`, `IR_AUX_FOG`, `IR_AUX_FOGSEL`). Vertex: `be0..7` user clip planes (`IR_AUX_CLIPPLANE`), `be8` the point size clamp's (min, max) (`IR_AUX_PSIZE`) |

Float sources (`TEMP INPUT CONST IMM BUMPENV`) are allowed in every
arithmetic, texture and comparison position. The other files only where
the table says (validated).

## 4. Source operands

```
v = fetch(file, index + rel)        rel: a0.<comp> or aL; IMM gives imm[]
v = (v[swz0], v[swz1], v[swz2], v[swz3])
if abs: v = |v|
v = mod(v)    NONE | BIAS: v - 0.5 | BX2: 2(v - 0.5) | COMP: 1 - v | X2: 2v
if neg: v = -v
```

For `CONST_BOOL` and `PRED` operands, `neg` is logical NOT and nothing else
applies. D3D's combined modifiers map as `BIASNEG = BIAS+neg`,
`SIGNNEG = BX2+neg`, `X2NEG = X2+neg`, `ABSNEG = abs+neg`. `_dz`/`_dw` never
reach the IR (§8).

## 5. Destination and result

Per written component c, in this order:

```
r = op result (component c)
r = r * 2^shift                     shift in -3..3 (_d8 .. _x8)
if sat:   r = clamp(r, 0, 1)        NaN -> 0
if range: r = clamp(r, -range, range); NaN -> 0  (ps 1.x fixed-point range)
written iff (mask & (1 << c)) and predicate(c)
predicate(c) = pred.file == NONE || (p0[pred.swz[c]] != pred.neg)
```

All sources of an instruction are read before its destination is written
(so `dp3 r0, r0, r1` is fine). Results are written per instruction, i.e.
the IR is sequential: there is no co-issue in the IR.

## 6. Opcodes

Positions are the source swizzle positions an op reads (`ir_src_positions`);
`ir_src_reg_mask` maps them through the swizzle.

| Op | Sources | Positions read | Result |
| --- | --- | --- | --- |
| `MOV ADD MUL MAD MIN MAX SLT SGE FRC FLR CMP CND LRP SGN` | 1-3 | = dst mask | component-wise: `s0`, `s0+s1`, `s0*s1`, `s0*s1+s2` (not fused), `fmin`, `fmax`, `s0<s1`, `s0>=s1` (1/0), `s0-floor(s0)`, `floor`, `s0>=0?s1:s2`, `s0>0.5?s1:s2`, `s2+s0*(s1-s2)`, sign |
| `DP2ADD` | 3 | s0,s1: xy; s2: x | `s0.x*s1.x + s0.y*s1.y + s2.x`, replicated |
| `DP3`, `DP4` | 2 | xyz / xyzw | `((x*x + y*y) + z*z) [+ w*w]`, replicated |
| `RCP RSQ EX2 LG2` | 1 | x | `1/x`, `1/sqrt(|x|)`, `2^x`, `log2(|x|)`, replicated |
| `POW` | 2 | x, x | `|s0.x| ^ s1.x`, replicated |
| `EXPP` (macro) | 1 | x | `(2^floor(x), x - floor(x), 2^x, 1)` — vs_1_x partial precision layout; `.z` may be computed with ≥ 10 bits |
| `LOGP` (macro) | 1 | x | `v = |x|`: `(exponent(v), mantissa(v) in [1,2), log2(v), 1)`; `v == 0`: `(-inf, 1, -inf, 1)` |
| `LIT` (macro) | 1 | x (for y,z), y w (for z) | `(1, max(x,0), x>0 && y>0 ? y^clamp(w, ±127.9961) : 0, 1)` |
| `DST` (macro) | 2 | s0: y z; s1: y w | `(1, s0.y*s1.y, s0.z, s1.w)` |
| `NRM` (macro) | 1 | xyz (+w) | `s0 * rsq(dot3(s0, s0))` incl. w |
| `SINCOS` (macro) | 1 | x | `x = cos`, `y = sin`; mask ⊆ .xy |
| `CRS` (macro) | 2 | xyz | cross product; mask ⊆ .xyz |
| `MOVA` | 1 | = mask | `a0.c = round(s0.c)`, `inst.round`: `FLOOR` (vs_1_x) or `NEAREST` = `floor(x + 0.5)` (sm2+) |
| `TEX` | 1 | coords of the target (+w with `PROJ`/`BIAS`, +z with `SHADOW`) | sample `inst.sampler` with target `inst.tex_target`; `IR_INSTF_TEX_PROJ`: coords / s0.w; `IR_INSTF_TEX_BIAS`: LOD bias s0.w; `IR_INSTF_TEX_SHADOW`: depth compare with the reference s0.z (below) |
| `TXL`, `TXD` | 1 / 3 | + w / gradients | explicit LOD / gradients (sm3) |
| `KIL` | 1 | xyzw | discard if **any** of the four components < 0 (the front end puts the components it wants tested in the swizzle) |
| `DSX`, `DSY` | 1 | = mask | screen-space derivatives (pixel stage) |
| `SETP` | 2 | = mask | `p0.c = s0.c <cmp> s1.c` |

Targets read `x` (1D, sampled as 2D at v = 0), `xy` (2D), `xyz` (cube
direction, 3D). Ops with no destination have `dst.file == NONE`.

**Depth compare** (`IR_INSTF_TEX_SHADOW`, OpenGL 1.4 3.8.14): a `TEX` of
a 1D or 2D target whose s0.z is the reference (a 1D lookup reads x and
z). The sampler holds the function (`sh_texture.compare`, the card's
TSC): each depth texel t of the lookup, the border's too, becomes
`(ref <cmp> t) ? 1 : 0` before the filter weights, a denormal texel or
reference compared as 0, and the filtered value becomes the sample by
the texture's depth mode (`sh_texture.depth_mode`: (d, d, d, 1),
(d, d, d, d) or (0, 0, 0, d)). A sampler without a compare ignores the
reference. Not with `PROJ` or `BIAS` (validated): the front end divides
by q and clamps the reference itself; the backend sends the reference as
one more TEX argument (`backend/nv50/design.md` section 3).

### Control flow

Structured, properly nested (validated): `IF s0` (`b#` or `p0`, `.x`,
`neg` = not) / `IFC s0 <cmp> s1` (`.x` each) … `[ELSE]` … `ENDIF`;
`REP i#` (count `.x`, clamped to 0..255) … `ENDREP`; `LOOP i#` (`aL = .y`,
count `.x`, `aL += .z` per iteration, `aL` restored after the loop) …
`ENDLOOP`; `BREAK` (honours `pred` using `pred.swz[0]`), `BREAKC s0 <cmp> s1`
leave the innermost REP/LOOP. The main program ends at its first top-level
`RET` (or the end); subroutines follow as `LABEL n` … `RET`; `CALL n`,
`CALLNZ n, cond`. Nothing produced from sm1 contains control flow.

## 7. What the backend must still do

* Scalarise; register allocation; emission.
* Expand the macro ops (`EXPP LOGP LIT DST NRM SINCOS CRS LRP CND CMP
  DP2ADD SGN FRC FLR`) with exactly the semantics above.
* Implement `dst.shift`, `dst.sat`, `dst.range` (NV50 has saturate; the
  ±range clamp needs min/max) and per-component predication.
* Source `abs`/`neg` (NV50 has both) and `mod` (BIAS/BX2/COMP/X2 cost one
  MAD/ADD each).
* Materialise `IMM` operands and `fdefs` (defs must be visible to relative
  reads — put them in the constant buffer).
* Place `IR_FILE_BUMPENV` and the ps 1.x constant clamp in the constant
  upload path (`const_clamp`).
* `TEX` with `PROJ`, cube/3D/1D targets, `KIL` -> discard, depth output.
* Out-of-range relative constant reads: the interpreter returns 0; match it
  or document a difference.

Guarantees the backend may rely on after `ir_validate`:

* Operand files are legal for their position; indices are in range
  (`TEMP < ntemp`, `INPUT < ninput`, …); `ADDR` is written only by `MOVA`,
  `PRED` only by `SETP`; masks are non-zero.
* Code from the sm1 front end is straight-line, and every temp / `a0`
  component it reads has been written before (§8, zero-initialisation).
* Every texture op on sampler s uses `m->sampler_target[s]`.

## 8. What the D3D front end lowers

| D3D | IR |
| --- | --- |
| `sub a, b` | `ADD a, -b` |
| `m4x4 m4x3 m3x4 m3x3 m3x2` | one `DP4`/`DP3` per row into the matching component, rows = consecutive registers (`c[a0.x+n+k]` with relative addressing); through a temp if the destination aliases a source |
| `rcp rsq exp log expp logp` | scalar ops read the **last** swizzle component (`.w` by default; Wine d3d8 test_scalar_instructions); the front end replicates it so the IR op reads position x |
| `exp` / `log` (sm1) | `EX2` / `LG2`; `expp` / `logp` -> `EXPP` / `LOGP` macros |
| `mov a0.x, s` (vs_1_x) | `MOVA` with `IR_ROUND_FLOOR` |
| `c[a0.x + n]` (vs_1_x, no address token) | `rel = a0.x` |
| `cnd` in ps 1.0-1.3 | selector replicated from position 0 of src0's swizzle (`r0.a`); ps_1_4 compares per component |
| co-issue `+` | sequential instructions; every register the second half reads that the first half writes is copied to a temp before the pair (parallel-read semantics; `IR_INSTF_COISSUE` marks the second half) |
| ps 1.x arithmetic results | `dst.range` = 1 (1.0-1.3) or 8 (1.4), or `opts.ps1_max_value` |
| ps 1.x constants | `m->const_clamp = 1`; def literals clamped at parse |
| vs `oD0/oD1` | `dst.sat = 1` |
| ps 1.x end of program | `MOV out(COLOR0), r0` |
| temps / `a0` read before written | `MOV r.c, l(0)` / `MOVA a0.c, l(0)` inserted at the start (D3D's validator rejects such shaders; this keeps the IR fully defined) |
| ps 1.0-1.3 `t#` read before any instruction wrote it | reads texture coordinate set # (Wine's model: `t#` starts as the coordinate); the first partial write copies the coordinate into the other components |
| `tex tN` | `TEX tN, in(TEXCOORD N), sN`, `PROJ` if stage N is projected (not for cube) |
| `texcoord tN` | `MOV_sat tN.xyz, in(TC N)`; `MOV tN.w, 1` (SDK: UVW1) |
| `texkill tN` / ps_1_4 `texkill r#/t#` | `KIL src.xyzz` (only x, y, z are tested in 1.x) |
| `texbem tM, tN` | `c = in(TC M)` (divided by w if stage M is projected); `c.xy += tN.xx * be(2M).xy + tN.yy * be(2M).zw`; `TEX tM, c, sM` |
| `texbeml` | as texbem, then `*= sat(tN.z * LSCALE + LOFFSET)` (all four components; the factor is clamped to [0,1] exactly like the fixed-function `BUMPENVMAPLUMINANCE` path in `frontend/ffps.c`, see `frontend/design.md`) |
| `texreg2ar / gb / rgb tM, tN` | `TEX tM, tN.wx / .yz / .xyz, sM` |
| `texm3x2pad/tex`, `texm3x3pad/tex/spec/vspec`, `texm3x3`, `texm3x2depth` | each row `DP3 h.k, in(TC row), tN`; then `TEX` with h, the reflection `R = 2N(N·E)/(N·N) - E` (E = `c#` or the rows' coordinate `.w`s), `(h.xyz, 1)`, or depth |
| `texdp3 tM, tN` / `texdp3tex` | `DP3 tM, in(TC M), tN` / `TEX` at `(dot, 0, 0, 0)` |
| `texm3x2depth`, `texdepth r5` | `depth = w == 0 ? 1 : z / w` (texdepth: `w = min(r5.g, 1)`), saturated, to `out(DEPTH0)` |
| ps_1_4 `texld rN, src[_dz/_dw]` | `TEX rN, src, sN`; `_dw` -> `PROJ`; `_dz` -> `PROJ` with swizzle `.xyzz` |
| ps_1_4 `texcrd rN, tM[_dz/_dw]` | `MOV` (not range clamped) or `RCP q, tM.z/w` + `MUL` |
| ps_1_4 `bem rN.rg, a, b` | two `MAD`s with `be(2N)` |
| `phase` | nothing (the two phases are one program) |
| `def` | `m->fdefs` |
| `dcl` (vs_1_1, DX9 style) | input semantics |

Texture sample results are never range clamped (they hold what the format
holds); arithmetic on them is.

## 9. Numerics: implementation-defined cases

D3D leaves these open or the reference rasterizer differs from IEEE. The
interpreter does the following; the GPU backend should match or the test
harness must know (`sh_float_close` treats ±inf and ±FLT_MAX as equal):

| Case | Interpreter |
| --- | --- |
| `rcp(±0)`, `rsq(0)`, `lg2(0)`, `logp(0)` | ±inf, +inf, -inf, `(-inf, 1, -inf, 1)` (the SDK pseudo-code uses ±FLT_MAX) |
| NaN through `sat` or the ps 1.x range clamp | 0 |
| `min`/`max` with one NaN | the other operand (`fminf`/`fmaxf`) |
| comparisons with NaN (`slt sge cmp cnd setp ifc`) | false |
| `frc(-tiny)` | can return 1.0 (fp32 rounding of `x - floor(x)`) |
| `inf * 0` in dot products | NaN (the NV50 HAL runs D3D programs with `ISA_FLAGS.MUL_ZERO_WINS`, which gives +0: backend/nv50/design.md sections 2 and 5) |
| `lit` with `y = 0`, `w = 0` | `z = 0` (no `0^0`) |
| relative constant read out of range | (0, 0, 0, 0) |
| `EXPP.z`, `LOGP.z` precision | full fp32 (D3D only promises partial precision) |
| `DSX`/`DSY` | 0 (one invocation, no neighbours) |
| `TEX` LOD | mip level 0 only; bias / LOD / gradients have no effect |
| unbound sampler | (0, 0, 0, 1) |
| cube face orientation | OpenGL 2.1 table 3.21 (assumed equal to D3D; tests depend only on the face) |
| uninitialised temps (other front ends) | 0 |
| `MOVA` of NaN / out of int32 range | 0 / saturated to [-2^31, 2^31-1] |
| `KIL` with a NaN component | NaN < 0 is false: not discarded by that component |

## 10. ps 1.x numbers the HAL must agree with

* Register range: 1.0-1.3 default `[-1, 1]`, 1.4 `[-8, 8]`. D3D has a
  single cap, `PixelShader1xMaxValue`, for all 1.x versions; hardware that
  reports ps_1_4 reports 8 and then 1.1 shaders get `[-8, 8]` too (Wine's
  d3d8 `cnd_test` relies on that: it builds 2.0 in a 1.1 register). The HAL
  should pass its advertised value as `opts.ps1_max_value`.
* Constants are `[-1, 1]` in every 1.x version.

## 11. Printed form (`ir_print`)

```
; ir v1 ps_1_4 (d3d) ntemp 19                 header
; in1 TEXCOORD1 .xyw (t1)                      slot, semantic, mask read, D3D register
; out0 DEPTH0 .x scalar (oDepth)
; s2 2d                                        sampler targets
; const_clamp 1
; def c3 = (1, 0.5, -2, 0)
   5  mad_x2_sat_clamp8 r1.xy, -r0_bx2.yyyy, |c[a0.x+3]|, l(1, 0, 0, 0)  ; @7
```

Instruction: `[+][(!p0.swz) ]op[_cmp][_floor|_nearest][_x2.._d8][_sat][_clampN][_pp] dst, src, ...`,
then `, sN target [proj] [bias] [shadow]` for texture ops and `; @token` when the
instruction came from a D3D instruction at that token offset. Source:
`[-|!][|]reg[|][_bias|_bx2|_comp|_x2][.swizzle]` (identity swizzle and full
masks are omitted). Control-flow bodies are indented. The golden prints in
`tests/fixtures/09_ir.txt` and `tests/test_ir.c` freeze this format.

## 12. For the fixed-function generators

* Build with `ir_emit` (append) / `ir_insert` (insert before an index) and
  the operand constructors in `ir.h`.
* `ir_module_init(m, stage)`, `m->source = IR_SRC_FFVS/FFPS`; allocate
  temps with `ir_new_temp`, I/O with `ir_input_slot`/`ir_output_slot` by
  semantic, samplers by setting `sampler_target[s]` and `sampler_mask`.
* Constants: use `IR_FILE_CONST` indices of the fixed-function constant
  buffer layout you define, `IR_FILE_IMM` for literals,
  `IR_FILE_BUMPENV` for bump mapping stages. A generator that reads
  constants relatively beyond `c255` sets `m->const_rel_range` after
  `ir_compute_usage`.
* Do not set `dst.range` (that is ps 1.x only); saturate colours with
  `dst.sat` where D3D's fixed function clamps.
* Finish with `ir_compute_usage(m)` and `ir_validate(m, diag)`; run the
  result through `sh_interp_run` in tests.

## 13. Stability

`IR_VERSION` changes on any incompatible change. Enumerations only grow at
the end; fields are not reordered. New ops need: op table entry
(`ir.c`), `ir_src_positions`, validator rules, printer, interpreter, a row
in §6 and tests.

## 14. Sources and interpretations

Token encodings: MinGW `d3d9types.h` (checked by `tests/test_d3dtok.c`).
Instruction semantics: DirectX 8/9 SDK instruction reference (as
remembered: the SDK is not in the repository) cross-read with Wine
`dlls/wined3d/glsl_shader.c` and `shader_sm1.c`, and Wine's d3d8 visual
tests for behaviour measured on Windows. These cases are decided as
follows; none is checked against the reference rasterizer or Windows
(the item is in `docs/open-points.md`, "Shaders"):

* `texbeml` luminance factor: applied to all four components (Wine) and
  clamped to [0,1]. The clamp is measured on Windows only for the
  fixed-function `BUMPENVMAPLUMINANCE` op (Wine d3d9 visual.c
  `fixed_function_bumpmap_test`: LSCALE=10/LOFFSET=10 and
  LSCALE=1000/LOFFSET=-1 both leave the base colour unchanged); `texbeml`
  drives the same bump-env unit, so it gets the same clamp. Wine's GLSL
  `texbeml` does not clamp.
* `texcoord` w: 1 (SDK "UVW1") vs Wine's interpolated w.
* `texkill` in 1.0-1.3 tests the texture coordinate, not a value a
  texture op wrote into the register.
* `texm3x3spec`/`texm3x3vspec`: R = 2N(N·E)/(N·N) - E with neither N nor E
  normalised. Wine normalises both (`-reflect(normalize(E), normalize(N))`),
  which gives R / |E|: the same direction, so identical for cube targets,
  but different coordinates for 2D/3D targets.
* ps 1.0 and vs 1.0 are treated exactly like 1.1.
* `texm3x2depth` also writes the depth value into its destination register
  (D3D leaves that register undefined).
