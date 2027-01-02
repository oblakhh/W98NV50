# shader/frontend: from D3D shaders and fixed-function state to IR

Here you find the front ends, which turn what an application gives the driver into the
compiler's vec4 IR: D3D shader bytecode (`vs_1_0`, `vs_1_1`, `ps_1_0` to
`ps_1_4`), the fixed-function state of Direct3D and OpenGL (as keys), and
the few programs the HAL draws for itself. They also append D3D's
fixed-function stages behind an application shader (fog, user clip
planes, point size clamp, 16-bpp dither) and transparency antialiasing's
sharpened alpha. What the D3D front end lowers
is in section 8 of `shader/ir/design.md`, the fixed-function
generators' contract (keys, constants, formulas, decisions) in
`design.md` here, and the compiler as a whole in `shader/README.md`.

| File | What |
| --- | --- |
| `d3dsm.c` | `sh_parse_tokens`: the D3D9 token decoder for every version, then the translation of shader model 1 into IR. sm2 and sm3 decode and stop with `SH_ERR_UNSUPPORTED` |
| `d3dtok.h` | D3D9 token encodings, value for value from MinGW's `d3d9types.h` (checked by `tests/test_d3dtok.c` against the real header) |
| `keys.h` | `struct ffvs_key`, `struct ffps_key`, the state block `struct ff_d3d_state`, D3D state numbers, `FF_KEY_VERSION` (12: GL 1.4's depth compare, `ffps_stage.shadow` from `ff_tss.shadow`. 13: `gl_pos_w`'s point distance, GL 1.4's attenuation. 14: `FFVS_FOGEYE_COORD`, GL 1.4's fog coordinate. 15: `ffps_key.a2c` and `a2c_ref`, the sharpened alpha. 18: `ffps_key.dblend`, the dither of a blended draw) |
| `ffkeys.c` | `ff_state_init`, `ff_state_set_rs/tss` (DP2 tokens), `ff_build_keys`, `ff_key_hash`, and the OpenGL-only key steps `ff_fog_distance` and `ff_gl_vertex` |
| `ffconst.h` | the constant layout (`c[]` indices) the HAL and gl/ fill |
| `ffvs.c`, `ffps.c` | `sh_build_ffvs`, `sh_build_ffps`: the vertex and pixel programs for a key (`ffps.c` with OpenGL's depth compare: the stage's lookup with the reference r / q saturated, design.md section 5) |
| `ffgen.h` | IR emission helpers shared by the generators (internal) |
| `fog.c` | the fog stage: in the fixed-function pixel program and behind a ps 1.x shader (`sh_parse_opts.ps_fog`) |
| `dither.c` | the 4x4 ordered dither into 16-bpp targets (key `dither`, `sh_parse_opts.ps_dither`), and its form for a blended draw (key `dblend`, `ps_dblend`) |
| `dither.h` | what that form takes from the card: how a 16-bit target stores a blended value |
| `a2c.c` | transparency antialiasing's sharpened alpha before alpha to coverage (key `a2c`, `sh_parse_opts.ps_a2c`: a constant width or the derivatives') |
| `internal.c` | `sh_build_internal`: `SH_INT_POS_VP` (a pass-through position program) and `SH_INT_ZCONV16_FP` (the 16-bit Z lock's conversion) |

## Build and test

Part of `libshader.a` (`make`), compiled with GCC and Open Watcom
(rule 2 of `CONTRIBUTING.md` "What the code relies on"). Tests in
`shader/tests` (`make test`):

| Test | What |
| --- | --- |
| `test_fixtures` | the D3D assembly fixtures (`fixtures/*.txt`) through `sh_parse_tokens` and the interpreter against hand-derived values |
| `test_asm`, `test_d3dtok`, `test_robust` | the test assembler, the token constants against MinGW's header, garbage and truncated token streams (no crash) |
| `test_ffkeys` | key layout and canonical keys, the DP2 setters, 2000 random states, and the digest of what 4200 Direct3D states compile to (`1db68e48`): an OpenGL change to the shared generators leaves it unchanged, or the test fails |
| `test_ff` | the generated programs in the interpreter against an independent model of design.md section 5 and against Windows results ported from Wine's visual tests |
| `test_ff_nv50` | `test_ff` again with every program compiled by the backend and run on the ISA simulator |
| `test_internal` | the internal programs |

The same fixtures and the fixed-function suite run on the card with
`make hw-test` (`shader/tests/gpu/README.md`).
