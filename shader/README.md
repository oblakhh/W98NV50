# shader/: the shader compiler

The G92 has no fixed-function hardware: every draw, Direct3D or OpenGL,
runs a vertex and a pixel program, and here you find the compiler that
produces them. It translates
Direct3D shader bytecode (vs 1.0-1.1, ps 1.0-1.4) and fixed-function
state into NV50 machine code plus the 3D-class state that goes with it,
and it carries the CPU interpreter and the ISA simulator the tests judge
it by. The Direct3D HAL (`hal32/`) and the OpenGL driver (`gl/`) link it
as source. `shader/include/shader.h` is its only public interface.

```
 D3D tokens --sh_parse_tokens (frontend/d3dsm.c)--> vec4 IR --+--> NV50 backend --> sh_program
 FF key ---- sh_build_ffvs/ffps (frontend/ff*.c) --> vec4 IR --+    (lower, opt,     (code + sh_nv50_info)
 internal -- sh_build_internal (frontend/internal.c) -> IR ----+     ra, emit, link)
                                                               +--> CPU interpreter (tests only)
```

## Parts

| Folder | What | Documents |
| --- | --- | --- |
| `include/` | `shader.h`: the public API (compile entry points, `struct sh_parse_opts`, `struct sh_program`, `struct sh_nv50_info`, the constant-buffer builders, `SH_DEBUG_*`) | the header |
| `frontend/` | the D3D front end, the fixed-function generators (keys, constants, fog, dither), the internal programs | `frontend/README.md`, `frontend/design.md` (the fixed-function contract) |
| `ir/` | the vec4 IR: structures, validator, printer, compile entry points | `ir/README.md`, `ir/design.md` (the IR contract: every operand, opcode and lowering rule) |
| `backend/nv50/` | the NV50 code generator and, in `sim/`, the ISA simulator | `backend/nv50/README.md`, `backend/nv50/design.md` (constant buffers, I/O, encodings, precision, what the card does) |
| `interp/` | the CPU interpreter and its software sampler: the executable definition of the IR and the test oracle (Linux only) | `interp/interp.h`, `ir/design.md` section 9 |
| `tests/` | `make test`'s shader tests, the fixtures, the key listings, the card runner | `tests/fixtures/README.md`, `tests/gpu/README.md` |

What it supports today: vertex shaders 1.0-1.1 and pixel shaders 1.0-1.4
with every modifier, co-issue and texture-addressing op. The whole
Direct3D fixed-function pipeline of DX5 to DX8 (lighting, blending and
tweening, fog, texture coordinate generation and transforms, eight
texture stages with bump mapping, point size, user clip planes, colour
keying, the 16-bpp dither) and OpenGL's differences from it
(OpenGL-only key fields set by `ff_fog_distance`, `ff_gl_vertex` and the
OpenGL stages, GL 1.4's depth compare among them: the IR's shadow
lookup, `ir/design.md` section 6),
D3D's fixed-function stages behind an application shader. The IR can
express shader models 2 and 3. The front end decodes them and stops with
`SH_ERR_UNSUPPORTED`, and the backend translates only what the driver
produces (`backend/nv50/design.md` section 7).

## Build

- `make` builds `build/libshader.a` (GCC) with the front ends, the IR,
  the backend and the interpreter. The simulator is linked only into the
  tests and `build/shader-gpu`.
- `shader/` compiles with GCC and Open Watcom (rule 2 of
  `CONTRIBUTING.md` "What the code relies on", the C99 subset of
  `docs/toolchain.md`), and `make watcom-check` checks it.
- `make win98` compiles it with MinGW into nv50hal.dll and nv50gl.dll,
  without the IR printer, the interpreter and the simulator.

## Test

| Check | What | Needs |
| --- | --- | --- |
| `make test` | `shader/tests/test_*`: the IR, the interpreter, the fixtures, the parser's robustness, the token constants, the fixed-function keys and programs (interpreter and simulator), the backend against the interpreter on the simulator, the bisecting switches | nothing |
| `make shader-hw-check` | every program the tests emit through envydis/envyas, the key listings in `tests/nv50/` | `ref/` (`tools/gen/fetch-refs.sh`) |
| `make hw-test` | `build/shader-gpu`: the same programs on the card | the card on vfio-pci, the VM off (`docs/testing.md`) |

**The tests one by one.**

- **shader** (`shader/tests/`): `test_aps` (3DMark2001's Advanced
  Pixel Shader water through the back end), `test_asm` (the test
  assembler against Microsoft's token streams), `test_d3dtok` (token
  constants against MinGW's `d3d9types.h`), `test_ff` (fixed-function
  generators against an independent reference and Windows-recorded
  results, also the pixel generator's OpenGL fields: every operation
  at every pair of stage shifts, 1125 cases, and the two four-argument
  operations over every selector, 88 cases, GL 1.3's dot3: its case `test_gl_dot3`
  runs 972 cases of both functions on an OpenGL stage against the
  reference), `test_ffkeys` (also the
  digest of what 4200 Direct3D states compile to, recorded before the
  OpenGL key fields existed: a change of the generators for OpenGL
  leaves it unchanged (the test fails otherwise). Also `ff_gl_vertex`'s
  canonical rules and the bad keys of
  `gl_light` and `tc_glgen`), `test_ff_nv50` (fixed function through
  the NV50 back end and the ISA simulator, including OpenGL's fog
  distance, lighting (88 vertices against GL 1.1 2.13.1: every light
  type, viewers, the spot's cone, the single colour, a long normal)
  and coordinate generation (72 vertices against 2.10.4 and the cube
  map extension)), `test_fixtures` (the hand-derived fixtures in
  `shader/tests/fixtures/`, README there), `test_internal` (the HAL's
  internal programs), `test_interp`, `test_ir`, `test_nv50` (key
  listings, direct-IR ops, 3000 random programs in the simulator),
  `test_nv50_fixtures`, `test_robust` (malformed streams and a fuzzer).

Expected values in fixtures are derived by hand from the D3D
definitions, not pasted from the interpreter, which is what the fixtures
test (`tests/fixtures/README.md`).
A difference between the backend (simulator or card) and the
interpreter is accepted only where `backend/nv50/design.md` section 5
documents it.

## Where the facts live

The hardware rules the backend obeys (texture result timing, the
register-group rule, `MUL_ZERO_WINS`, filter weights, flat shading) are
measured facts about the card: `docs/hw/3d.md`. How the HAL caches and
binds programs: `hal32/`. How OpenGL state becomes keys: `gl/design.md`.
