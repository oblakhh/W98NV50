# shader/ir: the vec4 intermediate representation

The IR is what every front end of the shader compiler produces and what
the NV50 backend and the CPU interpreter consume: a linear list of vec4
instructions with swizzles, masks, modifiers and an I/O table linked by
semantic. Here you find its data structures, the validator, the printer
and the compile entry points. Its meaning, operand by operand, is in
`design.md` (the contract, whose numbered sections code cites), and the
compiler as a whole in `shader/README.md`.

| File | Contents |
| --- | --- |
| `ir.h` | the module, instruction and operand structures, register files, opcodes, semantics, `IR_VERSION`, the operand constructors the front ends use |
| `ir.c` | the opcode table, `ir_src_positions`, `ir_src_reg_mask`, module init and teardown, `ir_emit`/`ir_insert`, temp and slot allocation, `ir_compute_usage` |
| `validate.c` | `ir_validate`: operand files per position, index ranges, structured control flow, sampler targets |
| `print.c` | `ir_print`, the printed form of design.md section 11 (Linux only: not linked into nv50hal.dll or nv50gl.dll) |
| `compile.c` | `sh_compile_tokens[_opts]`, `sh_compile_ffvs/ffps`: a front end followed by `sh_nv50_compile` |

## Build and test

Part of `libshader.a` (`make`), compiled with GCC and Open Watcom alike
(rule 2 of `CONTRIBUTING.md` "What the code relies on", checked by
`make watcom-check`). Tests (`make test`):
`shader/tests/test_ir.c` (construction, validation, the golden printed
form), `test_interp.c`, and the fixtures whose `expect ir` blocks freeze
the printed form (`shader/tests/fixtures/09_ir.txt`).

A change to the IR follows design.md section 13: `IR_VERSION` on any
incompatible change, enumerations grow only at the end, and a new opcode
needs its table entry, positions, validator rule, printer, interpreter,
a row in design.md section 6 and tests.
