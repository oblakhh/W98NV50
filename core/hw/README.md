# core/hw/ — register and method headers

Here you find the names and offsets of the G92's MMIO registers and of
the 2D, 3D and M2MF classes' methods, generated from envytools' rnndb.
Every part of the tree that touches the card takes its register and
method names from here (`core/`, `pushbuf/`, `hal32/`, `gl/`,
`shader/`), and nothing hand-defines a method. Below is what is
generated, from what, and how you regenerate it.

## Contents

| File | What | Origin |
| --- | --- | --- |
| `nv50_regs.h` | MMIO registers for chipset G92 (BAR0 offsets): PMC, PBUS, PTIMER, PFB, PFIFO, PGRAPH, the PDISPLAY interrupt registers | generated |
| `nv50_defs.h` | shared enums, bitsets and in-memory structures (IB entry, RAMFC, DMA objects, PDE/PTE, TIC/TSC, ...) | generated |
| `nv50_2d.h` | methods of class 0x502d (G80_2D) | generated |
| `nv50_3d.h` | methods of class 0x8297 (G84_3D, the 3D class the G92 uses) | generated |
| `nv50_m2mf.h` | methods of class 0x5039 (G80_M2MF) | generated |
| `nv50_regs_extra.h` | the few MMIO facts the generated headers do not carry (the PROM window, PTHERM's sensor and thermal inputs, and others), each with its source, cross-checked against rnndb by `make gen-check` | hand-written |
| `gen/gen_regs.py` | the generator: a self-contained re-implementation of the parts of envytools' `rnn.c` and `headergen.c` these files need, one variant per header | |
| `gen/test_gen_regs.py` | the generator's unit tests | |
| `gen/rnndb/` | the input: verbatim copies of the rnndb files the headers need (the closure of the root files' imports), `SNAPSHOT` with the upstream commit and each file's sha256, rnndb's license | |

The naming scheme (`<P>_<rnndb full name>`, `__ESIZE`/`__LEN` for
arrays, `__MASK`/`__SHIFT` for fields) is explained at the top of each
generated header.

## Regenerating

    make gen         # rewrites the five generated headers (and gl/gen/, the reference context programs)
    make test        # includes gen-stale: regenerates into build/gen and fails if core/hw differs
    make gen-check   # the headers against Mesa, nouveau and envytools' own rnn library (needs ref/)

Generated files are committed together with the generator and its input
(rule 4 of `CONTRIBUTING.md` "What the code relies on"), so a build
needs nothing from `ref/`. To take a newer rnndb,
copy the files into `gen/rnndb/`, update `SNAPSHOT` (the generator
refuses to run when the parsed set or a hash differs from it), run `make
gen` and review the diff of the headers. Anything the generator does not
understand is a hard error, not a guess.

Indexed MMIO macros use `UL` constants so the 16-bit nv50.drv can include
them. `gen_regs.py` fails if an indexed class-method macro could exceed
`0x7fff`.

The reference context programs the tests hold the core's generator to
(`core/tests/ctxprog/`) are made by a different tool from nouveau's
`ctxnv50.c`: `make gen-ctxprog` (`tools/gen/extract-ctxprog.sh`,
`docs/hw/ctxprog.md`).
