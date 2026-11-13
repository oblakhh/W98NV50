# shader/tests/gpu — the shader tests on the GTS 250 (phase 4)

Phase 4's exit criterion (DESIGN.md): every shader test matches the CPU
interpreter, run on the card. So far the backend has only been checked
against the ISA simulator (`backend/nv50/sim`), which decodes with
envytools' tables and computes with envytools' bit-exact FP/SFU models,
but makes explicit ASSUMPTIONs where the references are silent
(`backend/nv50/README.md`). This directory runs the same programs on the
3D engine and reads the results back.

- `gpu3d.c`, `gpu3d.h`: a small 3D-engine driver over the core on Linux
  (nv50tool's VFIO path, `tools/linux/bringup.c` channel helpers):
  buffers for code, constants, render targets, textures; program and
  linkage state from `sh_nv50_info` / `sh_nv50_link`; immediate-mode draws;
  a fence the 3D engine releases after rendering; read-back through BAR1.
- `run_gpu.c` (built as `build/shader-gpu`, not one of the `test_*`
  programs `make test` runs): the fixture harness (`test_fixtures.c`) with a GPU
  hook, like `test_nv50_fixtures.c` does for the simulator. Runs only under
  `make hw-test` (the card bound to vfio-pci, the Win98 VM off).

The method sequences follow Mesa's nv50 driver (`nv50_screen_init_hwctx`,
the state validators, the 3D blitter), cited per step in `gpu3d.c`.

## Plan

Each step is done when its check passes on the card and the result is in
`docs/hw/STATUS.md`.

| Step | What | Done when |
| --- | --- | --- |
| S0 | 3D engine on the card: the rest of the 3D context init, a pitch-linear render target, VP and FP code upload, constant buffers, immediate-mode triangle, fence after rendering, read-back | a triangle drawn with a vs_1_1 / ps_1_1 pair compiled by our backend reads back exactly (colour inside, clear colour outside), at BGRA8 and RGBA32F |
| S1 | Pixel programs: every ps fixture without textures. A generated vertex program outputs the fixture's inputs as constants (w = 1, so interpolation keeps them exact); the program under test writes oC0..oC3 to RGBA32F targets; a discarded pixel keeps the clear value. A fragment position input (`IR_SEM_POSITION`: window z, 1 / w) comes from the rasteriser: the triangle is drawn at the fixture's z (within [0, 1]: `DEPTH_CLIP_NEGATIVE_Z` discards the rest), w = 1 only (1 / w != 1 and x, y are skipped) | every such fixture matches the interpreter within the backend tolerance, or differs only in a documented hardware behaviour (HWDIFF) that the simulator reproduces |
| S2 | Vertex programs: every vs fixture. One point; `VP_RESULT_MAP` takes HPOS from the constant map values (0x40 / 0x41), so the point lands at a known pixel whatever the program computes, and routes all o[] words into a generated pass-through pixel program (flat inputs, MRT outputs), several draws if needed. Clip-distance outputs are read back as words too: the runner clears `CLIP_DISTANCE_ENABLE` / `SEMANTIC_CLIP` and starts the FP inputs at map entry 4 (`sh_nv50_link` puts the planes there and the inputs behind them; the card follows that layout: hw-test 2026-11-07); the planes themselves come from the vertex aux c-space (`SH_NV50_CB_AUX`, buffer 3 as in the HAL), bound when `aux_count` is set (until 2026-11-08 the runner left it unbound and the epilogue read 0 or stale words) | as S1, for the vs fixtures |
| S3 | Textures: TIC/TSC, 2D textures (pitch-linear), then cube and volume maps (block-linear layout) | the texture fixtures (ps_1_x tex*, projected and cube lookups, texkill, bem) match |
| S4 | The rest: fixed-function programs (`test_ff_nv50`), `test_nv50` unit programs, and one micro-test per simulator ASSUMPTION (exit on a skipped instruction, `ld c[]` beyond the bound, cube major-axis pre-division, MUL_ZERO_WINS in mul and mad) | every ASSUMPTION is confirmed or corrected in the simulator and the README, and the suites pass on the card |
| S5 | Phase 4 exit | STATUS.md gate, owner sign-off |

Progress: **S0 done 2026-11-02** (`build/shader-gpu smoke`: the triangle at
BGRA8 and RGBA32F, 0 wrong pixels; STATUS.md). **S1 and S2 2026-11-02**
(`build/shader-gpu fixtures`): all 75 pixel fixtures without textures or
depth output and all 38 vertex fixtures match the interpreter, and all 113
equal the simulator bit for bit. **S3 2026-11-03**: 2D and cube textures
(cube maps block-linear on PTE kind 0x74; kind 0 traps LINEAR_MISMATCH):
153 of 160 fixture programs match, all bit for bit as the simulator; with
a Z32_FLOAT zeta buffer (kind 0x40) and block-linear colour targets the 7
that write depth too: **all 160 fixture programs match on the card**
(2026-11-03). **S4 (started 2026-11-03)**: the fixed-function suite
(`build/shader-gpu ff`): 3305 of 3394 program runs match the interpreter or
differ as the simulator predicts; the texture unit's filter weights were
measured (`build/shader-gpu filter`) and are modelled in the sampler
(`weight_bits`) and the simulator (`tex_weight_bits`). The run-to-run
variation was the backend reusing registers a texture fetch still writes
(fixed: fetches write only the components read). Cube maps: the face table
holds on the card, ties and the zero direction now follow it, and cube
faces are clamped (`build/shader-gpu cube`). Volume textures (block-linear,
4 GOBs deep) with the trilinear weights measured (`build/shader-gpu tri`):
**the fixed-function suite passes on the card, 8110 checks, 0 failures, 0
skipped** (2026-11-03). The simulator's model assumptions, measured
(`build/shader-gpu assume`, 2026-11-03): `ld c[]` bounds, cube
normalisation and MUL_ZERO_WINS as assumed. An exit flag on a predicated
instruction ends the program even when the predicate is false; the
simulator now models that (the backend never emits it). `test_nv50`'s
programs on the card (`build/shader-gpu nv50`, 2026-11-03): 3027 runs, 0
failures, after two findings it brought: texture coordinates (WRAP before
scaling, NaN as 0; the sampler follows) and texture results (a read waits
only on the fetch's first register; the backend now emits a wait).
Linked programs on the card: test_nv50's vs_1_1 -> ps_1_4 pair at w = 1, 2
and 0.5 (24 draws), and test_ff_nv50's 1103 fixed-function VP -> FP
chains drawn as points (`ff`); none fail. **S4 done**; `make hw-test`
runs smoke, fixtures, ff and nv50 (22 s). Next: S5, the owner's
sign-off.

Files: `gpu3d.[ch]` the 3D driver, `gpu_stage.[ch]` one program run on the
card (shared), `fixtures_gpu.c` the fixture harness, `ff_gpu.c` the
fixed-function suite, `run_gpu.c` the commands (smoke, fixtures, ff,
the probes filter, cube, tri, `assume
[exit|cbound|cube|zerowins|texmask|texinf|texwrap|texraw]`, and `nv50
[-v] [first count]`). `assume_gpu.c` holds the micro-tests, `nv50_gpu.c`
runs test_nv50.c's programs. `msaa_gpu.c` is T10's multisampling check
(`msaa [2|4|8]`, docs/plans/fsaa-plan.md F1); `bw_gpu.c` the bus baseline of
docs/plans/fsaa-compression-plan.md C0 (`bw`: the clocks, 2D fill and copy
GB/s, full-screen quads at 1x/2x/4x/8x uncompressed; numbers only);
`comp_gpu.c` its C2 (`comp [4|8] [render|write2d|exhaust|stale]`):
compressed 0x78/0x79 targets against uncompressed ones, read back only
through the GPU (2D copy, M2MF, the resolve), COMP_ENABLE 0/1, the
uncompressed alias that shows whether blocks are stored compressed, the
2D engine writing compressed targets, tag exhaustion, stale tags; the
header comment of comp_gpu.c says what each line means. Neither is in
`make hw-test` until its first card run was clean (tools/linux/hw-test.sh).
`zconv_gpu.c` (`zconv [check|time]`, 2026-11-13): the HAL's 16-bit Z
lock on the card (hal32/d3d/zpass.c, shader.h `SH_INT_ZCONV16_FP`): a
1600x1200 Z32_FLOAT depth (kind 0x40) holding every whole step, every
rounding edge with two floats on either side, the specials and random
bit patterns, sampled as a texture into an R16 target and compared with
hal32/d3d/zconv.h pixel for pixel (block-linear and pitch-linear targets
in VRAM, a pitch-linear one in system memory, an R32_FLOAT TIC, a depth
the ROP cleared in the same batch); `time` prints the pass and M2MF
timings. `zconv check` is in `make hw-test` (its first run was clean).

Debugging switches (environment):
- `GPU3D_TRACE=1` prints each program's code offsets.
- `GPU3D_CODE_RING=bytes` shrinks the code ring, so code addresses are
  reused sooner.
- `GPU3D_CODE_START=vp,fp` sets the first offsets.
- `NV50_GPU_POISON=v` (with `NV50_GPU_POISON_REG=n`): before each pixel
  program of `nv50`, a program leaves every register, or only $r<n>, at
  v. Registers keep what earlier programs left.
- `NV50_GPU_TEXDUMP=1`: the first fetch's results become the output.
- `NV50_GPU_KILLDUMP=1`: the first discard becomes a flag, and the
  output is the flag and the values it compared.
- `NV50_GPU_INSERT=w0:w1,...`: instructions inserted after each fetch,
  together with KILLDUMP. `FF_GPU_DUMP=n` dumps the first n
failing fixed-function runs (inputs, textures, IR; code words in
`build/ff-gpu-fail-N.words` for envydis).
