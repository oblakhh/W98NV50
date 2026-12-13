# tools/gen: generators and checks

Here you find the host-side generators that produce committed files
from committed inputs, and the checks that keep the Windows side honest without running
Windows: the Open Watcom subset, the api.h layout, the PE and NE audits,
the post-link fixes, the release version, and the cross-checks against
the reference sources in `ref/`. Python scripts run with `python3 -I`.
The targets that run them and what each proves are in
[docs/build.md](../../docs/build.md), and the toolchain facts they
enforce in [docs/toolchain.md](../../docs/toolchain.md).

| File | What | Run by | Needs |
| --- | --- | --- | --- |
| `fetch-refs.sh [--status\|--latest]` | the `ref/` clones at the pinned commits (docs/build.md "Reference sources and pins") | by hand | network |
| `watcom_check.py` | `make watcom-check`, eight steps: the probes, the portable sources under wcc386 with warnings as errors, the core's imports, the 16-bit headers and drv16's DDI headers under wcc, the api.h layout, the NE fixup trap, the linked `nv50core.vxd`'s helper modules, `test_logring` built with wcc386 and run | `make test` | Open Watcom (SKIP without) |
| `watcom_probes/` (27 files) | one Open Watcom fact each, with its `expect:` line. A Watcom update that changes a fact fails there (docs/toolchain.md "Open Watcom: the portable subset") | watcom-check step 1 | Open Watcom |
| `abi_layout.py` | api.h's layout read out of the objects of four compilers. Every u64 at a multiple of 8 (rule 3) | watcom-check step 5 | |
| `check_portable.py` | the Watcom subset by regex, plus the core-only rules (no C library, no floating point). No Watcom needed | `make test` | |
| `check_version.py` | the release version: `core/include/nv50core/version.h` against itself, the INF's `DriverVer` and `Provider`, the version resources' product names and the top of the three user documents (docs/build.md "The version") | `make test` | |
| `check_imports.py` | PE import audit against the Win98 SE export lists (`tools/win98/exports/win98se/`). `exports` makes the lists | every MinGW binary's build, `make mingw-check` | |
| `check_ne.py check\|dump` | NE audit: dangling segment fixups, module indexes, fixup chains, entry table, the version resource's lengths, the expected Windows version | `nv50.drv`, the Win16 tools | |
| `w9xfix.py vxd\|check-vxd\|expver\|shared\|check-shared` | post-link fixes that replace vmdisp9x's fixlink: LE objects executable with relocation base 0, the NE expected version, PE sections shared | the VxD, nv50.drv, the HAL | |
| `check_headers.py` | `make gen-check`: seven checks of the generated register headers against Mesa's rnndb headers, nouveau constants, envytools' librnn and lookup | `make gen-check` | `ref/`, the envytools build |
| `rnnwalk.c` | an independent oracle over envytools' librnn (full-set equality with the generated headers) | gen-check step 4 | the envytools build |
| `extract-ctxprog.sh [--check\|--disasm]`, `ctxprog/` (`harness.c`, `shim/`, `nouveau/` verbatim with `SOURCE`) | the NV92 context programs from nouveau's generator, run by a host harness once per parameter set in the script (`tpc8`, `tpc7`: named by TPC count) | `make gen-ctxprog`. `--check` in `make test` | envydis for `--disasm` |
| `mmt2trace.py` | MMIO traces: convert nouveau's, normalise ours, compare, check, update, srccheck | `make test`, `make gen-traces` | `ref/linux` for srccheck |
| `nvapeek2dump.py` | `nvapeek` output to `nv50tool dump`'s format | `tools/linux/nouveau-dump.sh` | |
| `nvbios_fixture.py` | the VBIOS init-script listing as a test fixture: the committed listing of `test_bios`'s synthetic ROM (`core/tests/bios/synthetic-scripts.txt`), and at test time a card ROM's listing (none is committed) | `make gen-bios`, `test_bios` | `nvbios` |
| `d3dasm.c`, `d3dasm.h` | a D3D shader assembler for tests (host) | the shader tests, `shader-gpu`, d3d8test's build-time shaders | |
| `ddi_layout_check.sh [--layout-only]` | `make ddi-check`: `hal32/ddi` against the reference DDI headers. `--layout-only` compiles the layout checks alone | `make ddi-check`, `make test` | MinGW. `ref/` for the full check |
| `drv16_layout_check.py` | `make drv16-check`: `drv16/ddi16` against vmdisp9x's DDK headers | `make drv16-check` | `ref/vmdisp9x`, Open Watcom |
| `rs2c.py` | windows-rs bindings to a C header (Microsoft's own declarations as a reference) | `make ddi-check` | `ref/windows-rs` |
| `gldispatch.py extract\|gen\|check-ref` | the OpenGL 1.1 entry table of the ICD: `extract` (gldrv.h to `gl/gen/gl11.in`), `gen` (`gl/gen/gl_entries.[ch]`, `gl_list.[ch]`: implemented, derived and stub entries, the extension and core entries of `glext.in`, `GL_ARB_texture_compression`'s seven names derived from the core compressed commands, each leaving its number in `gl_entry_cur` for the log line of a GL error), `check-ref` (the input against Mesa's gldrv.h and ReactOS's glfuncs.h, `gl/glapi.h`'s enums against Mesa's GL/gl.h, `gl/wgl.h`'s values against Mesa's GL/wglext.h) | `make gen-gl`. `gen-stale` in `make test`. `check-ref` in `make gen-check` | `ref/` for `check-ref` |
| `dxtc_check.c` | `make dxtc-check`: `gl/dxtc.c`'s S3TC encoder against Mesa's libtxc_dxtn (compiled from `ref/mesa`) on made images and a corpus, and its decoder against `gl/tests/dxtref.c` (docs/build.md "Cross-checks") | `make dxtc-check` | `ref/mesa` |
| `dxtc_corpus.py` | PAM files for `dxtc-check`'s corpus from a game's `.pk3` textures, into a directory under the gitignored `tmp/` | by hand | Pillow, the game's files |
| `doccheck.py [--stats\|--update-baseline\|--hits FILE...\|--census REV [REV2] [--ledger FILE...]]`, `doccheck-baseline.json` | `make doc-check`, the documentation checker: links, anchors and citations of `.md` files in code and documents as errors, the wording counts against the baseline as warnings, `--hits` for a file's strong words, `--census` for what the documents lose between two revisions (the list below the table) | `make test`. `--census` by hand before a commit that moves or removes text | git for `--census` and the hash count |
| `tests/test_gen_tools.py`, `tests/test_doccheck.py` | the checkers' self-tests | `make test` | |

`doccheck.py` in detail (docs/README.md "Checking the documents"):

- An error, which fails `make test`: a relative Markdown link whose file
  or anchor does not exist, a citation of a `.md` file that does not
  resolve, a cited section number that is neither a numbered heading nor
  a numbered item under one, a quoted heading that is neither a heading,
  a bold run-in title, a table's first cell nor an `<a id>`, a dated
  entry the cited history file does not hold, a gitignored file cited as
  a source.
- How a name resolves: a document names a file relative to itself, to
  the repository root or to `docs/`, or by a unique tail of its path.
  Code names it relative to the source file's folder or one of its
  parents, or to the repository root. A path may wrap after a slash.
- Not checked as sources: `ref/`, the archive (`docs/history/`,
  `docs/hw/history.md`). A history file and a plan may name files that
  do not exist.
- A warning: a wording count of the live documents above
  `doccheck-baseline.json`, more citations of archived plans in code
  than the baseline holds.
- Two of the wording counts are about how a document sounds. The strong
  words are "never", "must" and "always" in prose, counted in every live
  document but `CLAUDE.md`, the history files and the plans. An opening,
  the first paragraph after the title, counts when it does not say "you"
  or "your", or when it speaks about the document or its audience ("It
  is for", "This document describes", "The single list"). `CLAUDE.md`
  is left out of the openings.
- `--stats` prints the counts per file, `--update-baseline` writes them.
  `--hits FILE` prints each strong word of a file with its line, and
  whether its opening counts.
- `--census REV [REV2]` takes every number of three or more digits,
  every number with a unit, every date and every code span that left a
  changed document, and lists those that no tracked file of the newer
  tree and no `--ledger` file holds.

The register-header generator itself lives with its input in
`core/hw/gen/` (`gen_regs.py`, `test_gen_regs.py`, the rnndb snapshot).
