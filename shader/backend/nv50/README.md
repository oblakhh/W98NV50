# NV50 backend — contract and notes

Turns a validated vec4 IR module (`shader/ir/README.md`) into NV50 (Tesla,
G92) machine code plus the 3D class state the HAL needs
(`struct sh_nv50_info` in `shader/include/shader.h`). Entry point:
`sh_nv50_compile`; `sh_compile_tokens[_opts]` = D3D front end + this.

Everything here comes from reading envytools, Mesa and nouveau. **Nothing
has run on a GTS 250 yet**; every statement about the hardware is "from
source, unverified on hardware" until the phase 4 hardware tests exist.

| File | Role |
| --- | --- |
| `isa.h` | every encoding constant, each with its g80.c / Mesa source |
| `nv50.h`, `lir.c` | scalar low-level IR (LIR) |
| `link.c` | I/O layout, `sh_nv50_info`, `sh_nv50_link`, constant upload reference |
| `lower.c` | IR -> LIR: scalarise, macros, modifiers, shift / sat / range |
| `opt.c` | copy propagation, coalescing into register blocks, dead code |
| `ra.c` | first-fit interval register allocation |
| `emit.c` | LIR -> 64-bit instructions |
| `backend.c` | `sh_nv50_compile` |
| `sim/` | ISA simulator for the tests (Linux only, not in libshader) |

## 1. Constant buffers (the HAL / fixed-function contract)

Each program type (vertex, fragment) has 16 c-spaces bound with
`SET_PROGRAM_CB` (program, index, buffer) as in Mesa
`nv50_shader_state.c`. The backend uses two:

| c-space | `sh_nv50_info` field | Contents |
| --- | --- | --- |
| 0 = `SH_NV50_CB_USER` | `cb_user` | float constants: `c#` at byte `16 * #`, components x y z w at +0 +4 +8 +12, IEEE float32 |
| 1 = `SH_NV50_CB_AUX` | `cb_aux` | pixel programs: bump-env of stage s at vec4 `2s` = (MAT00, MAT01, MAT10, MAT11) and `2s+1` = (LSCALE, LOFFSET, 0, 0); stages in `bumpenv_mask` |

Rules for the user c-space image (reference implementation:
`sh_nv50_build_user_cb`, used by the tests):

1. Start from the application's constants (unset ones read 0).
2. Replace every entry listed in `info.defs[0..ndef)` (`def c#` in the
   shader) — for absolute **and** relative reads, so the patched image is
   per program, not per device. Re-patch when the bound shader changes.
3. If `const_clamp > 0` (ps 1.x), clamp every entry to
   `[-const_clamp, const_clamp]`. Def values arrive already clamped.
4. Bind at least `user_cb_vec4` vec4: the highest absolutely addressed
   `c#` + 1 or the highest def, and with `const_rel` at least the module's
   `const_rel_range` (0 = 256, D3D's constant file; the fixed-function
   vertex program with indexed blending declares 2168). Bound sizes are
   multiples of 256 bytes (isa.rst, "c0[]-c15[]").

The bump-env image is not clamped. Immediate values never live in a
c-space; they are `mov b32 $r, imm` in the code.

Fixed-function programs (`shader/frontend/FF.md`, `ffconst.h`) use the
same two c-spaces with the same rules: their `c[]` layout (matrices,
lights, material, fog, TEXTUREFACTOR at FF pixel `c0`, D3DTSS_CONSTANT at
`c3..c10`, ...) is user c-space 0 at its own indices, no defs and no
clamp (`const_clamp` 0); bump mapping reads `IR_FILE_BUMPENV`, i.e. the
aux c-space 1 in exactly the ps 1.x layout above, so the HAL fills c1 the
same way for both. `tests/test_ff_nv50.c` runs the FF programs through
this contract (`sh_nv50_build_user_cb` / `_aux_cb`, `sh_nv50_link`).

Relative addressing: `mova` computes `$a(c+1) = floor(x) * 16` with
`cvt rmi s32` and `shl $a, $r, 4`; the read is `ld b32 c0[$a + 16 * n + 4 *
comp]`. Address arithmetic is 16-bit (isa.rst: 16-bit address registers
and c[] addressing), so negative indices wrap to large byte offsets. The
IR wants out-of-range reads to give 0: this holds if reads at or beyond the
bound size return 0 (**assumed**, D3D10 behaviour, not documented in the
references) — except that indices `<= -4096` or `>= 4096` wrap back into
the c-space.

Textures: the TIC index and the TSC index of a texture op are both the D3D
sampler / stage number (`texauto ... $tN $sN`). 1D textures are sampled as
2D at v = 0, so bind them as 2D textures of height 1.

## 2. Program I/O conventions

**Vertex programs** (Mesa `nv50_vertprog_assign_slots`):

- IR input slot k is hardware attribute k (at most 16). `vp_attr_en[2]`
  (`VP_ATTR_EN(0..1)`) enables the components the program reads; enabled
  components are packed in attribute order into `a[]` words, which is
  where the program reads them (`mov b32 $r, a[4 * word]`). `input_map[k]`
  = attribute index. A program without inputs enables attribute 0 (.xyzw),
  as Mesa does ("HW will shout at us").
- Outputs go to `o[]` words with `st b32 o[]` at the end of the program.
  POSITION0 is always output 0 at words 0..3 (all four, unwritten
  components store 0); the other outputs follow in IR slot order with only
  their written components (FOG / PSIZE: `.x`). `info.out[]` gives
  `slot[c]` per component; `vp_result_count` is `VP_REG_ALLOC_RESULT`;
  `vp_psize_slot` the point size word.

**Fragment programs** (Mesa `nv50_fragprog_assign_slots`):

- Interpolant 0 is position.w (`FP_INTERPOLANT_CTRL.UMASK_W`); the program
  computes `w = rcp(interp v[0])` once and reads every non-flat input with
  `interp $r, v[addr], w` (perspective). Inputs follow in IR slot order,
  non-flat first, flat (`IR_IOF_FLAT`) last, enabled components packed.
  `fp_interp` = UMASK | COUNT_NONFLAT | COUNT (OFFSET is filled in by
  `sh_nv50_link`). Position x/y/z, VPOS and VFACE inputs are not
  translated yet.
- Colour output i is in result registers `$r(4i)..$r(4i+3)` at exit;
  depth follows the colours (`fp_depth_reg`, `$r4` for one colour).
  `fp_result_count` = `FP_RESULT_COUNT`. `fp_control` = `FP_CONTROL`
  (MULTIPLE_RESULTS, EXPORTS_Z, USES_KIL), `fp_ctrl_196c` =
  `FP_CTRL_UNK196C` (0x11 with depth, as Mesa). Unwritten result
  components hold garbage.
- Colours are interpolated with perspective. D3D flat shading
  (`D3DSHADE_FLAT`) is left to `SHADE_MODEL` (unverified that it affects
  `interp`; otherwise colour inputs need `IR_IOF_FLAT` and a recompile).

**Both:** `gpr_count` (`*_REG_ALLOC_TEMP`) = highest register + 1, at least
4, and at least `fp_result_count` for fragment programs. Programs end with
the exit flag on the last instruction (or an `exit nop`).

**Linkage** (`sh_nv50_link`, Mesa `nv50_fp_linkage_validate` without
geometry programs, two-sided colour, clip distances and stream output):
result map entries 0..3 are HPOS x y z w, then one entry per FP input
component, matched by semantic and index; components the VP does not
write read 0, or 1 for w (map values 0x40 / 0x41). PSIZE is appended with
`SEMANTIC_PTSZ`. The test `test_nv50.c test_linkage` runs a VP and an FP
through the simulator connected by this map.

## 3. Instruction subset

All long (64-bit) forms. Mnemonics as envydis prints them; encodings and
their sources are in `isa.h`.

| Group | Instructions |
| --- | --- |
| data | `mov b32 $r $r`, `mov b32 $r imm` (long immediate), `ld b32 c<n>[$a+off]`, `mov b32 $r a[off]` (VP), `st b32 o[off] $r` (VP), `interp` linear / perspective / flat (FP) |
| float | `add [sat] f32`, `mul f32`, `add [sat] f32 (mul a b) c` (mad), `min/max f32`, `set f32 <cc>` (to a register, or to `$c0` only), `presin`, `preex2` |
| sfu | `rcp`, `rsqrt`, `lg2`, `ex2`, `sin`, `cos` |
| convert | `cvt f32 f32` (abs / neg / sat), `cvt rmi f32 f32` (floor), `cvt rmi s32 f32` (mova), `cvt rn f32 u32` (logp) |
| integer | `and/or b32`, `shr u32 imm`, `shl $a $r imm` |
| texture | `texauto [cube]`, `texbias`, `texlod`, all four results |
| control | `(lg $c0) discard`, predicated `mov` (selects), exit flag / `exit nop` |

Macro expansions: `slt/sge` = set + `and 1.0f`; `cmp/cnd` = set to `$c0` +
two predicated movs; `frc` = x - floor(x); `lrp` = mad(s0, s1 - s2, s2);
`sgn` from two sets; dot products mul + mad chain in the IR's summation
order; `pow` = ex2(y lg2|x|) with y = 0 -> 1 and |x| = 1 -> 1 (powf); `expp`, `logp` (exponent and
mantissa from the float bits), `lit`, `dst`, `nrm`, `sincos`, `crs`
exactly per IR README section 6; `kil` = min over the tested components,
set, predicated discard; cube coordinates divided by the major axis
(Mesa `handleTEX`); projection = rcp(w) * coordinates.

Result modifiers: shift = mul by 2^shift; sat = the add / mad saturate
flag (folded into the producing add / mad, otherwise `add.sat x, -0.0`);
ps 1.x range = max then min. `mul.sat` does not exist before G200
(g80.c `s36satg200`, F_SM12), `cvt.sat` does not flush NaN (g80.c), hence
add.sat.

## 4. Encodings I am not sure of

- **Exit encoding**: isa.rst's format table says word 1 bits 0-1 = 1 join,
  2 exit; g80.c `tabroot` and Mesa's emitter say 1 exit, 2 join. We use 1
  (envydis prints "exit"). If isa.rst were right, every program would end
  in a join and run off the end.
- **`exit nop` predicate**: Mesa emits it with predicate field 0
  ("never"); we use "always". Either works if the exit ignores the
  predicate.
- **`set` to `$c`**: which flags `set` writes. float.rst: "CDST.SZ are set
  according to DST"; we rely on Mesa's convention (set to flags, then
  predicate `lg` = true, `e` = false, from `handleSLCT` / `emitCondCode`).
- **Perspective `interp`**: that mode 2 multiplies the interpolated value
  by the source register comes from Mesa's use (`OP_PINTERP` with
  `rcp(interp(position.w))`), not from documentation.
- **preex2 / presin output format**: only the g80.c comment at
  `preex2` describes it; ex2/sin/cos simply consume it.
- **Cube coordinates**: whether `texauto cube` needs the major axis
  normalised to 1 (Mesa does it; so do we).
- **`ld c[]` beyond the bound size** returning 0, and the 16-bit wrap.
- **`interp cent`** (centroid, word 1 bit 16): encoded, never emitted by
  the sm1 front end, untested.

## 5. Precision and documented differences from the interpreter

Tolerance of the backend tests: `|sim - interp| <= 2^-14` absolute or
relative (`sh_float_close`), or the fixture's own tolerance if larger.
The simulator runs every program three times: SFU results correctly
rounded, and pushed to the worst-case error in each direction. Bounds
used (PTX ISA manual, `.approx.f32` descriptions, **as remembered** — not
in ref/): rcp 1 ulp, rsqrt 2^-22.9 relative, ex2 2^-22.5 relative, lg2
2^-22.6 absolute, sin/cos 2^-20.9 absolute. 2^-14 covers the longest
chains in the fixtures (lit's pow: |w| <= 128 times the lg2 error gives
2^-16.1 relative). Discontinuous functions of SFU results (comparisons,
floor, texel choice, kill) may flip under the error model; the tests
report those as "sensitive", not as failures (one fixture: "tex without
projection wraps", a coordinate exactly on a texel boundary that reaches
the FP through perspective interpolation, i.e. through rcp).

Where the hardware may visibly differ from the interpreter:

| Case | Interpreter | Backend / hardware model |
| --- | --- | --- |
| NaN through the ps 1.x range clamp | 0 | -range (max/min return the non-NaN operand) |
| NaN through sat | 0 | 0 if add/mad.sat flush NaN as PTX defines .sat (assumed) |
| -0 through sat | +0 | +0 (assumed) |
| perspective-interpolated inputs | exact | interp(A/w) * w, a few ulp |
| projected texture coordinates | x / w | x * rcp(w): point sampling exactly on a texel edge may pick the neighbour |
| lit with y = +inf and w = 0 | 1 | NaN |
| logp of NaN | NaN | .x = 128 |
| denormal inputs to logp / anything | exact | NV50 flushes f32 denormals (assumed, not modelled) |
| expp.x / ex2 input | exact | quantised to 7.23 fixed point by preex2 |
| sincos outside [-pi, pi] (D3D's allowed range) | exact | presin range reduction, error grows |
| cube lookup with a zero or infinite direction, projected w = 0 | sampler's choice | undefined |
| min/max of -0 and +0 | libm | sign unspecified |
| mova of NaN | 0 | 0 (cvt to s32 of NaN, assumed) |
| relative read with index <= -4096 or >= 4096 | 0 | aliases another constant |

## 6. Validation

- `make test` runs `test_nv50_fixtures` (all 156 non-error shader
  fixtures: parser -> interpreter vs parser -> backend -> simulator, and
  the fixtures' hand-derived expectations) and `test_nv50` (key programs
  against reviewed listings, ops outside sm1, 3000 random IR programs,
  linkage, API).
- `make shader-hw-check` disassembles every program those tests emit with
  envydis `-m g80 -V g84 -O vp|fp` (G92 is g80.c's "G84:G200" variant):
  no unknown bits allowed; assembles the text back with envyas (with
  `long` prefixes) and requires identical words; checks the key listings
  in `shader/tests/nv50/` line for line. `UPDATE=1` rewrites the listings
  (review the diff).
- The simulator (`sim/`) decodes with g80.c's tables and fields, copied
  with line numbers, independently of `isa.h`. Its model assumptions are
  marked ASSUMPTION in `sim.c` and are the uncertain points of sections 4
  and 5.

## 7. Extending to sm2 / sm3

- Control flow: LIR basic blocks; NV50 `bra`, `joinat`/`join`, `prebrk` /
  `brk`, `call` / `ret` (g80.c `tabc`); liveness across blocks in `ra.c`
  (intervals become live ranges over the block order); copy propagation
  and the first-use loads in `lower.c` (inputs, constants, immediates,
  1/w) must move to the entry block or become per-block.
- Predication (`setp`, `pred`): `$c` registers and predicated
  instructions; `set` to `$cN` already exists.
- Derivatives (`dsx`/`dsy`): `quadop` (Mesa `emitQUADOP`); implicit-LOD
  texturing inside divergent flow needs Mesa's quadon/quadpop handling.
- More than one colour output, VPOS / VFACE inputs, relative input /
  output addressing (sm3), vertex texture fetch (`texlod` in VPs).
- The 64-register immediate-form limit does not apply: only long forms
  with 7-bit register fields are used (128 registers).
