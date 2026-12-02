# NV50 backend: design

The backend turns a validated vec4 IR module (`shader/ir/design.md`) into
NV50 (Tesla, G92) machine code plus the 3D class state the HAL and the
OpenGL driver need (`struct sh_nv50_info` in `shader/include/shader.h`).
Entry point: `sh_nv50_compile`; `sh_compile_tokens[_opts]` = D3D front
end + this. This document is the contract for its users (the constant
buffers, the program I/O, the state they set) and the record of the
encodings and hardware behaviour it relies on, with the evidence for
each. The file table and how to test are in `README.md` beside it.

Everything here comes from reading envytools, Mesa and nouveau, and is
checked on the GTS 250 (`make hw-test`, `shader/tests/gpu`): every
emitted program matches the CPU interpreter on the card. The hardware
rules the backend obeys and how each was measured are in
`docs/hw/3d.md`; a statement below marked "inferred" is one the card has
not been probed for in isolation.

Contents: 1. Constant buffers; 2. Program I/O conventions; 3. Instruction
subset; 4. Encodings and behaviour: evidence; 5. Precision and documented
differences from the interpreter; 6. Validation; 7. What the backend does
not translate.

## 1. Constant buffers (the HAL / fixed-function contract)

Each program type (vertex, fragment) has 16 c-spaces bound with
`SET_PROGRAM_CB` (program, index, buffer) as in Mesa
`nv50_shader_state.c`. The backend uses two:

| c-space | `sh_nv50_info` field | Contents |
| --- | --- | --- |
| 0 = `SH_NV50_CB_USER` | `cb_user` | float constants: `c#` at byte `16 * #`, components x y z w at +0 +4 +8 +12, IEEE float32 |
| 1 = `SH_NV50_CB_AUX` | `cb_aux` | driver-side constants (`IR_FILE_BUMPENV`, `ir.h` layout, `IR_MAX_AUX` = 24 vec4, bind when `aux_count` != 0). Pixel programs: bump-env of stage s at vec4 `2s` = (MAT00, MAT01, MAT10, MAT11) and `2s+1` = (LSCALE, LOFFSET, 0, 0) (stages in `bumpenv_mask`); the fog stage behind an application pixel shader at 16 (FOGCOLOR), 17 (end, 1/(end-start), density), 18 (depth select A, B). Vertex programs: user clip planes 0..7 as the application set them (clip space) for the clip epilogue, and at 8 the (min, max) the point size epilogue clamps to |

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
   multiples of 256 bytes (isa.rst, "c0[]-c15[]"): **zero the padding**
   between `user_cb_vec4 * 16` and the rounded-up bound size. A relative
   read that lands there reads whatever the buffer holds on hardware; the
   simulator and the interpreter return 0.

The aux image is not clamped (`sh_nv50_build_aux_cb` copies it as is), which
is why the fog stage's constants live there and not in the application's
clamped `c0-c7`. Immediate values never live in a c-space; they are
`mov b32 $r, imm` in the code.

Fixed-function programs (`shader/frontend/design.md`, `ffconst.h`) use the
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
bound size return 0 (measured, `docs/hw/3d.md` "Constant buffers"),
except that indices `<= -4096` or `>= 4096` wrap back
into the c-space.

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

- The first interpolants are the position components the program reads
  (an `IR_SEM_POSITION` input: window x, y, window depth z, and w = 1 /
  clip w, like `gl_FragCoord`), in x y z w order, w always present
  (`FP_INTERPOLANT_CTRL.UMASK`, `nv50_fragprog_assign_slots`; Mesa's
  `TargetNV50::parseDriverInfo` places `SV_POSITION` at 0 with `wposMask`).
  They are read with linear `interp` (Mesa `handleRDSV` `SV_POSITION`);
  the program computes `w = rcp(interp v[posw])` once and reads every
  other non-flat input with `interp $r, v[addr], w` (perspective). The
  linker leaves the position input out of the result map. Inputs follow
  in IR slot order, non-flat first, flat (`IR_IOF_FLAT`) last, enabled
  components packed. `fp_interp` = UMASK | COUNT_NONFLAT | COUNT (OFFSET is
  filled in by `sh_nv50_link`). Position z and w are what the table-fog
  epilogue uses (`frontend/fog.c`); x, y are laid out and the 16-bpp
  dither reads them (`frontend/dither.c`). The card runner draws at
  w = 1 and checks z only (`docs/open-points.md`, "Shaders"); the
  dither's 4x4 pattern lines up with D3D's window pixel at 2560 of 2560
  pixels (`d3dtest legacy` in the reference VM, 2026-11-10). VPOS and VFACE inputs
  are not translated (section 7).
- Colour output i is in result registers `$r(4i)..$r(4i+3)` at exit;
  depth follows the colours (`fp_depth_reg`, `$r4` for one colour).
  `fp_result_count` = `FP_RESULT_COUNT`. `fp_control` = `FP_CONTROL`
  (MULTIPLE_RESULTS, EXPORTS_Z, USES_KIL), `fp_ctrl_196c` =
  `FP_CTRL_UNK196C` (0x11 with depth, as Mesa). Unwritten result
  components hold garbage.
- Colours are interpolated with perspective. D3D flat shading
  (`D3DSHADE_FLAT`) is `SHADE_MODEL` FLAT, which flattens the interpolants
  `SEMANTIC_COLOR` names: `COLR_NR` of them from `FFC0_ID`, the first
  after HPOS and the clip distances. So `assign_fp` places the COLOR0 and
  COLOR1 inputs first, whatever order the program declared them in (Mesa
  gets that from its varying order: "put front/back colors right after
  HPOS"); a program that reads a texture coordinate before its colour
  would otherwise have the coordinate at `FFC0_ID` and FLAT would flatten
  it instead of the colours. The front ends do not rely on SHADE_MODEL
  FLAT for the colours (what it does to them, and the cases that showed
  both: `docs/hw/3d.md` "Rasterisation and interpolation"). Under flat
  shading they mark COLOR0 and COLOR1
  `IR_IOF_FLAT` (keys.h `ffps_key.flat`, shader.h
  `sh_parse_opts.ps_flat`): flat inputs, last in the layout, read with
  the flat interpolation mode, not counted in `COLR_NR`; among the flat
  inputs the colours come first, COLOR0 then COLOR1, so that a two-sided
  linkage names them as one run. On the card the flat colour inputs at
  the end of the map with `FFC0_ID`/`COLR_NR` give the provoking
  vertex's back colour (`docs/hw/3d.md` "Two-sided colours"). A review
  of both trees (2026-11-21, about 4900 Direct3D fixed-function pairs,
  flat and smooth) found Direct3D's programs bit-identical; only a ps 1.x
  under `D3DSHADE_FLAT` that reads v1 before v0 gets another, consistent
  slot order (the same picture).

**Both:** `gpr_count` (`*_REG_ALLOC_TEMP`) = highest register + 1, at least
4, and at least `fp_result_count` for fragment programs. Programs end with
the exit flag on the last instruction (or an `exit nop`).

**Program-independent state the HAL sets** (values for D3D, no geometry
programs, no stream output; Mesa writes the same methods in
`nv50_fp_linkage_validate`, `nv50_shader_state.c` ~558-596, and
`nv50_vbo.c` ~810-813; names from rnndb `g80_3d.xml` / `nv50_3d.xml.h`):

| Method | Value | Why |
| --- | --- | --- |
| `ISA_FLAGS` (0x1690) | `MUL_ZERO_WINS` (0x00010000) | D3D9-era "0 * anything = 0" rules; Mesa sets it for programs with legacy math rules (`nv50_ir_from_nir.cpp` ~942, `info->io.mul_zero_wins = nir->info.use_legacy_math_rules`). rnndb: "floating-point 0 multiplied by anything (including NaN and -0) gives +0". The backend tests run the simulator in this mode; see section 5 for what it changes against the interpreter. |
| `VP_GP_BUILTIN_ATTR_EN` | 0 | no vertex id / instance id / primitive id inputs |
| `SEMANTIC_PRIM_ID` | 0 | |
| `SEMANTIC_CLIP` | `(0 << 8) \| 4` | no clip distances (Mesa: `(clpd_nr << 8) \| 4`) |
| `SEMANTIC_LAYER`, `SEMANTIC_VIEWPORT`, `LAYER`, `GP_VIEWPORT_ID_ENABLE` | 0 | no layer / viewport outputs |
| `GP_ENABLE` | 0 | no geometry program |
| `SEMANTIC_COLOR` | `sh_nv50_link` value; `CLMP_EN` optional | D3D below sm3 clamps vertex colours, but the front end already saturates `oD0`/`oD1` (`shader/ir/design.md` section 8) and the FF generators saturate their colours, so CLMP_EN is not needed for correctness |
| `SEMANTIC_PTSZ`, `VP_RESULT_MAP*`, `FP_INTERPOLANT_CTRL`, `NOPERSPECTIVE_BITMAP` | `sh_nv50_link` | per program pair |

**Linkage** (`sh_nv50_link`, Mesa `nv50_fp_linkage_validate` without
geometry programs, clip distances and stream output):
result map entries 0..3 are HPOS x y z w, then one entry per FP input
component, matched by semantic and index; components the VP does not
write read 0, or 1 for w (map values 0x40 / 0x41). PSIZE is appended with
`SEMANTIC_PTSZ`. **Two-sided colours** (Mesa's `light_twoside` case):
when the VP writes back colours (`IR_SEM_BCOLOR` 0, 1: OpenGL's
two-sided lighting) and the FP reads a colour, the back colours come
right after HPOS and the clip distances, before the FP's inputs, each
with the components the FP reads of the front one (a back colour the VP
does not write reads (0, 0, 0, 1)); `SEMANTIC_COLOR` names them
(`BFC0_ID`), the front colour inputs where they are (`FFC0_ID`, flat ones
too) and their components (`COLR_NR`), and `sh_nv50_linkage.two_side` is
1, for the client's `VERTEX_TWO_SIDE_ENABLE`. Without them `BFC0_ID` =
`FFC0_ID`. `sh_nv50_info` has no new field, so `SH_NV50_INFO_VERSION` stays. The test `test_nv50.c test_linkage` runs a VP and an FP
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
| texture | `texauto [cube]`, `texbias`, `texlod`, all four results; the arguments the coordinates (a 1D lookup's (s, 0)), then a depth compare's reference (`IR_INSTF_TEX_SHADOW`'s s0.z), then a bias or LOD |
| control | `(lg $c0) discard`, predicated `mov` (selects), exit flag / `exit nop` |
| quad | `quadop f32` with the lanes `dx` and `dy` (FP: `DSX` and `DSY`, one quadop a component) |

Macro expansions: `slt/sge` = set + `and 1.0f`; `cmp/cnd` = set to `$c0` +
two predicated movs; `frc` = x - floor(x); `lrp` = mad(s0, s1 - s2, s2);
`sgn` from two sets; dot products mul + mad chain in the IR's summation
order; `pow` = ex2(y lg2|x|) with y = 0 -> 1 and |x| = 1 -> 1 (powf); `expp`, `logp` (exponent and
mantissa from the float bits), `lit`, `dst`, `nrm`, `sincos`, `crs`
exactly per IR design.md section 6; `kil` = min over the tested components,
set, predicated discard; cube coordinates divided by the major axis
(Mesa `handleTEX`); projection = rcp(w) * coordinates.

Result modifiers: shift = mul by 2^shift; sat = the add / mad saturate
flag (folded into the producing add / mad, otherwise `add.sat x, -0.0`);
ps 1.x range = max then min. `mul.sat` does not exist before G200
(g80.c `s36satg200`, F_SM12). On G92 no saturate flushes NaN to 0
(`hwtest/g80_fp.cc` line 208: `fnz` needs chipset >= 0xa0), so add.sat
and cvt.sat behave the same there; the backend uses add.sat (same cost,
also right on GT200).

## 4. Encodings and behaviour: evidence

Hardware-verified means envytools' hwtest (`ref/envytools/hwtest/`, run
against real NV50-family chips) checks it bit for bit.

- **Exit flag = word 1 bits 0-1 = 1** (2 = join): g80.c `tabroot` lines
  1548-1549, Mesa `emitInstruction` (`code[1] |= 0x2` join / `0x1` exit,
  `nv50_ir_emit_nv50.cpp` ~2146-2149), and the hwtest kernels, which end
  in `0xf0000001 0xe0000781` (`g80_fp.cc` fp_prep_code ~119-120,
  `g80_sfu.cc` sfu_prep_code ~104-105). isa.rst's "Instruction format"
  table says the opposite and is wrong (it carries a todo right below it).
- **`exit nop` with the always predicate** (`0xe0000781`): hardware-
  verified, the same hwtest kernels. Mesa's `OP_EXIT` uses predicate 0
  ("never"); the backend does not emit that variant. Covered by the key program
  `fp_cmp_exit_nop`.
- **`set` to `$c`**: hardware-verified by `g80_fp.cc` fcmp (~423-436):
  true gives 0xffffffff and `$c` = 2 (S), false gives 0 and `$c` = 1 (Z);
  the predicates `lg` (= ~Z) and `e` (= Z & ~S) then select true / false
  (isa.rst predicate table). Condition bits in the instruction: l = 1, e =
  2, g = 4, u = 8 (`g80_fp.cc` `cmpbit`, nvhw `fp.h` `enum fp_cmp`).
- **Perspective `interp`** multiplies the interpolated value by the source
  register: misc.rst ("Gets interpolated FP input, optionally multiplying
  by a given value") and Mesa's `OP_PINTERP` with
  `rcp(interp(position.w))`. Not covered by hwtest.
- **preex2 / presin output** (7.23 fixed point, specials 0x40000000 NaN,
  0x40800000 inf, sign bit): nvhw `sfu.c` `sfu_pre`, hardware-verified by
  `g80_sfu.cc`; the simulator uses that model.
- **Cube coordinates divided by the major axis** before `texauto cube`
  (Mesa `nv50_ir_lowering_nv50.cpp` `handleTEX` ~782-795): needed on
  the card (`docs/hw/3d.md` "Cube maps").
- **A depth compare's reference is one more TEX argument after the
  coordinates** and before a bias or LOD (Mesa
  `NV50LoweringPreSSA::handleTEX` "dref comes before bias/lod", `emitTEX`
  argc + 1 for a shadow target): a 2D lookup's (s, t, ref) and a 1D
  one's (s, 0, ref) both have argc 3 in word 0 bits 22-23; the function
  is the TSC's. On the card the compare takes that argument
  (`docs/hw/3d.md` "Depth compare"); the key listing
  `fp_tex_shadow` holds the words.
- **`ld c[]` at or beyond the bound size returns 0** (`docs/hw/3d.md`
  "Constant buffers"). The 16-bit address wrap at indices beyond +-4096
  is taken from isa.rst, not measured.
- **`interp cent`** (centroid, word 1 bit 16): encoded per g80.c, never
  emitted by the sm1 front end.
- **Derivatives are `quadop`** (g80.c line 1417; envytools
  `tesla/cuda/misc.rst` "quadop"): SRC1 is read from another lane of the
  pixel's quad (`dx` this lane ^ 1, `dy` this lane ^ 2), then each lane
  applies its own operation (add, subr, sub, mov2) to it and SRC2. Mesa's
  `OP_DFDX` and `OP_DFDY` (`emitQUADOP` lane 4 with 0x99 and lane 5 with
  0xa5, SRC1 and SRC2 the same register) give every lane the difference
  across x or y of its own row or column. The backend emits exactly
  that, never with the exit flag. The simulator runs one thread as lane
  0 of a quad whose lanes hold the same values, so a derivative is 0
  there, as in the interpreter. Only transparency antialiasing's
  sharpened alpha emits them (`frontend/a2c.c`); the card's derivatives
  are judged through it by `gl-gpu`'s taa configurations with the
  derivatives' width (`docs/hw/3d.md` "In OpenGL").

## 5. Precision and documented differences from the interpreter

The simulator computes with envytools' bit-exact models of the G80-family
FP ALU and SFU (`sim/nvhw/`, copied from envytools f102b82; the models the
hwtest programs check silicon against), with G92's saturate and the
HAL's `MUL_ZERO_WINS`. The interpreter computes with libm in IEEE float.
The tests compare them with `|sim - interp| <= 2^-14` absolute or relative
(`sh_float_close`), or the fixture's own tolerance if larger. That
tolerance is for the hardware-versus-libm difference only: the SFU
approximations measured on the model are rcp 2^-23.28 relative, rsqrt
2^-22.94, ex2 2^-22.71, sin/cos 2^-21.49 absolute, lg2 about 2^-22
absolute; the longest chain in the fixtures, lit's pow with |w| <= 128,
amplifies lg2's error to about 2^-15.5 relative.

A mismatch beyond the tolerance is accepted only if one row of this table
explains it: the tests re-run the simulator with that one behaviour
switched to the interpreter's and require a match (`test_nv50.c`
`classify`, `test_nv50_fixtures.c`). Every fixture program matches
without any of them (192 programs, `make test`, 2026-11-19); of 100000
random IR programs 99738 match outright and every other one is explained
by these rows (a run of `test_nv50`'s random generator by hand;
`make test` runs 3000).

| Case | Interpreter | G92 (model) | Source |
| --- | --- | --- | --- |
| 0 * inf, 0 * NaN in mul / mad (e.g. nrm of a zero vector, projection with w = 0) | NaN | +0 with `MUL_ZERO_WINS` | rnndb ISA_FLAGS; nvhw `fp32_mul` / `fp32_mad` `FP_ZERO_WINS` (mad with zero-wins is not covered by hwtest: "XXX wtf?") |
| NaN through sat | 0 | NaN (stays NaN) | `g80_fp.cc` line 208 (`fnz` false below chipset 0xa0), `fp.c` `fp32_sat` |
| NaN through the ps 1.x range clamp | 0 | -range (max / min return the non-NaN operand) | `fp.c` `fp32_minmax` |
| -0 through sat | +0 | +0 | `fp32_sat` |
| mad | product rounded, then the sum | product truncated toward zero, then the sum rounded: up to 1 ulp | `fp.c` `fp32_mad` (`shr64(res, 24, fc ? FP_RZ : rm)`) |
| min / max of -0 and +0 | first operand (glibc) | max gives +0, min gives -0 ("different signs, pick the positive one" for max) | `fp32_minmax` |
| denormal inputs and results | kept | flushed to 0 by every float op | `FP_FTZ` in every float op `g80_fp.cc` checks |
| rcp, rsqrt, lg2, ex2, sin, cos | libm | the approximations above; a comparison, floor, texel choice or kill on such a result can flip | nvhw `sfu.c` |
| ex2 / expp input | exact | quantised to 7.23 fixed point; magnitude >= 128 gives inf / 0 | `sfu_pre` |
| sincos outside [-pi, pi] (D3D's allowed range) | exact | fixed-point range reduction, error grows with the magnitude | `sfu_pre` |
| perspective-interpolated inputs | exact | interp(A/w) * w | |
| projected texture coordinates | x / w | x * rcp(w): point sampling exactly on a texel edge may pick the neighbour | |
| logp of NaN | NaN | .x = 128 | backend expansion |
| mova of NaN | 0 | 0 | `fp32_to_u64` (NaN -> 0) |
| cube lookup with a zero or infinite direction | sampler's choice | undefined | |
| relative read with index <= -4096 or >= 4096 | 0 | aliases another constant | 16-bit addressing |


**Texture filtering.** The texture unit rounds linear filter weights to
1/256; the measured rule for bilinear and volume lookups, the cube-map
ties and the coordinate rules (WRAP before scaling, NaN) are in
`docs/hw/3d.md` "Filtering weights", "Coordinates" and "Cube maps". The
interpreter keeps exact weights (the D3D reference);
`sh_texture.weight_bits = 8` gives the card's rule in the sampler, and
`tex_weight_bits` in the simulator, which the card runner sets. A NaN
coordinate becomes 0 in the sampler too (`sampler.c coord()`). A depth
compare's lookup weighs the compared 0s and 1s with the same weights,
and compares a denormal texel or reference as 0, in the sampler as on
the card (`docs/hw/3d.md` "Depth compare").

**Texture results.** A fetch's results arrive asynchronously, and a
read waits for them only through the aligned group of four registers
that holds the fetch's first destination register (the measurements,
random program 2217 and 3DMark2001's Advanced Pixel Shader water:
`docs/hw/3d.md` "Texture results arrive asynchronously"). The backend
therefore:

- writes only the components that are read, packed from the first
  register (opt.c `tex_masks`);
- emits `mov b32 # $rfirst` before the first instruction that touches
  the results without reading the first register (emit.c `tex_wait`);
- places every texture block (width 4) on a multiple of 4 (ra.c): one
  aligned group per fetch, never shared by two fetches in flight.

The simulator reports a stale read, an ALU write into an unread fetch
register and a block that does not start on a multiple of 4 as errors.
`SH_DEBUG_TEX_UNALIGNED` (shader.h) restores the old placement, for
comparisons in the guest (the HAL's `PsDebug` switch).

**Bisecting aids (`sh_parse_opts.debug`, shader.h `SH_DEBUG_*`).** The
front end can replace a ps 1.x colour output by an intermediate while
keeping the shader's own result in the program (times 0), so every fetch
and the order of its instructions stay; the backend can place blocks the
old way, wait after every fetch, or turn every implicit-LOD fetch into
`texlod` with LOD 0. `tests/test_aps.c` checks all of them on the APS
water.
## 6. Validation

- `make test` runs `test_nv50_fixtures` (every non-error shader
  fixture: parser -> interpreter vs parser -> backend -> simulator, and
  the fixtures' hand-derived expectations) and `test_nv50` (key programs
  against reviewed listings including the exit-nop ending, ops outside
  sm1, 3000 random IR programs, linkage, API).
- `make shader-hw-check` disassembles every program those tests emit with
  envydis `-m g80 -V g84 -O vp|fp` (G92 is g80.c's "G84:G200" variant):
  no unknown bits allowed; assembles the text back with envyas (with
  `long` prefixes) and requires identical words; checks the key listings
  in `shader/tests/nv50/` line for line. `UPDATE=1` rewrites the listings
  (review the diff).
- `make hw-test` runs the same programs on the card
  (`shader/tests/gpu/README.md`).
- The simulator (`sim/`) decodes with g80.c's tables and fields, copied
  with line numbers, independently of `isa.h`, and computes with the
  nvhw models (section 5). Its model is measured on the card where the
  references are silent (`build/shader-gpu assume`; `docs/hw/3d.md`
  "Shader ISA behaviour", "Constant buffers", "Cube maps"): the exit
  flag on a false predicate (so the backend puts exit only on
  unpredicated instructions), `ld c[]` beyond the bound size,
  `texauto cube`'s major axis, MUL_ZERO_WINS. No ASSUMPTION is left in
  `sim.c`.

## 7. What the backend does not translate

The front ends the driver uses produce shader model 1 and fixed-function
programs only; the backend translates exactly what they produce. Anything
else in the IR (design.md of the IR, its sm2/sm3 parts) fails with
`SH_ERR_UNSUPPORTED` and a message naming it:

| Not translated | Where it stops |
| --- | --- |
| control flow (`IF`, `REP`, `LOOP`, `CALL`, ...) | `lower.c` |
| predicates (`SETP`, predicated instructions) | `lower.c` |
| gradients (`TXD`), vertex texture fetch | `lower.c` |
| relative temp, input or output addressing; constants relative to `aL` | `lower.c` |
| VPOS, VFACE and other fragment inputs beyond the position | `link.c` |

Explicit LOD and bias (`texlod`, `texbias`, IR `TXL` and `TEX` with
`IR_INSTF_TEX_BIAS`) are emitted directly, which is right only while the
LOD or bias is the same for the four pixels of a quad ("bias needs to be
same for everything, or else", g80.c ~1453, ~1457; Mesa's `handleTXB` /
`handleTXL` split a quad by value). Nothing the driver compiles breaks
that: the sm1 front end produces neither, and `SH_DEBUG_*`'s LOD-0 mode
uses a constant. Several colour outputs are laid out by `link.c` (colour
i at `$r(4i)`, `FP_CONTROL` MULTIPLE_RESULTS) but no front end produces
more than COLOR0, so no test runs them. Only long (64-bit) forms with
7-bit register fields are emitted, so the 64-register limit of the
immediate forms does not apply (128 registers).

Shader models 2 and 3 are not supported; the decision, and the notes on
what the NV50 has for each row above, are in `docs/history.md`
"Overturned and parked".
