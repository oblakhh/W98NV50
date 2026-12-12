# shader/backend/nv50: the NV50 code generator

Here you find the backend, which compiles a validated IR module into G92 machine code and the
3D-class state that goes with it (`struct sh_nv50_info`): attribute
enables, the result map, interpolants, register counts, the constant
buffers to bind. It serves the Direct3D HAL and the OpenGL driver alike.
The contract with its users and the hardware facts it relies on are in
`design.md` (code cites its numbered sections), the IR it reads in
`shader/ir/design.md`, and the compiler as a whole in
`shader/README.md`.

| File | Role |
| --- | --- |
| `backend.c` | `sh_nv50_compile`: lower, optimise, allocate, emit, link |
| `lower.c` | IR -> LIR: scalarise, expand the macro ops, source modifiers, shift / saturate / range |
| `nv50.h`, `lir.c` | the scalar low-level IR (LIR) |
| `opt.c` | copy propagation, coalescing into register blocks, dead code, texture write masks |
| `ra.c` | first-fit interval register allocation, texture blocks on a multiple of 4 |
| `emit.c` | LIR -> 64-bit instructions, the texture wait |
| `isa.h` | every encoding constant, each with its g80.c / Mesa source |
| `link.c` | I/O layout, `sh_nv50_info`, `sh_nv50_link`, the constant-buffer images (`sh_nv50_build_user_cb`, `sh_nv50_build_aux_cb`) |
| `sim/` | the ISA simulator for the tests: envytools' g80.c tables and its bit-exact FP/SFU models (`sim/nvhw/`, copied from envytools f102b82). Linux only, not in libshader |

## Build and test

The backend is part of `libshader.a` (`make`), compiled with GCC and Open
Watcom (rule 2 of `CONTRIBUTING.md` "What the code relies on") and linked into nv50hal.dll and nv50gl.dll by
MinGW.

| Check | What it runs |
| --- | --- |
| `make test` | `test_nv50_fixtures` (every non-error shader fixture: interpreter against backend + simulator), `test_nv50` (key programs, 3000 random IR programs, linkage, the API), `test_ff_nv50` (the fixed-function suite on the simulator), `test_aps` (the bisecting switches) |
| `make shader-hw-check` | every emitted program through envydis and envyas (no unknown bits, identical words), the key listings in `shader/tests/nv50/` line by line. `UPDATE=1` rewrites the listings (review the diff). Needs `ref/envytools` |
| `make hw-test` | the same programs on the card (`shader/tests/gpu/README.md`) |

A mismatch between simulator and interpreter is accepted only where one
row of design.md section 5 explains it, and the tests check that by
switching that one behaviour.
