# shader/tests/gpu: the shader tests on the card

Here you find the runner of the shader compiler's tests on the GTS 250's
3D engine. It runs them from Linux and reads the results back: the same fixtures, the
fixed-function suite and `test_nv50`'s programs that `make test` checks
against the CPU interpreter and the ISA simulator
(`backend/nv50/design.md`), plus probes that measured what the
references leave open (filter weights, cube maps, texture results, the
simulator's model assumptions) and later 3D-engine checks
(multisampling, compression, the HAL's 16-bit Z conversion). Every
emitted program it runs matches the interpreter, or differs only as the
simulator predicts. The hardware findings are in `docs/hw/3d.md`, and
how you run the card tests safely in `docs/testing.md`.

The program is `build/shader-gpu` (built by `make`, not one of the
`test_*` programs `make test` runs). It needs the card bound to vfio-pci
and the Windows 98 VM off. `make hw-test` runs the suites that have
passed once (`tools/linux/hw-test.sh`).

## Files

| File | What |
| --- | --- |
| `gpu3d.c`, `gpu3d.h` | a small 3D-engine driver over the core on Linux (nv50tool's VFIO path, `tools/linux/bringup.c`'s channel helpers): buffers for code, constants, render targets and textures, program and linkage state from `sh_nv50_info` / `sh_nv50_link`, immediate-mode draws, a fence the 3D engine releases after rendering, read-back through BAR1, new targets only after the GPU is done with the old ones (a fixture the runner skips leaves its clear queued, and without the wait that clear writes the freed pages: `gr: TRAP_PROP ... RT_FAULT` lines in the kernel's log, 2026-11-30). The method sequences follow Mesa's nv50 driver (`nv50_screen_init_hwctx`, the state validators, the 3D blitter), cited per step |
| `gpu_stage.c`, `gpu_stage.h` | one program run on the card (shared by the suites) |
| `fixtures_gpu.c` | the fixture harness (`test_fixtures.c`) with a GPU hook, as `test_nv50_fixtures.c` has for the simulator |
| `ff_gpu.c` | the fixed-function suite (`test_ff.c`, `test_ff_nv50.c`) on the card |
| `nv50_gpu.c` | `test_nv50.c`'s programs on the card |
| `assume_gpu.c` | the micro-tests of the simulator's model where the references are silent |
| `msaa_gpu.c` | multisampled targets, sample positions, the resolve, alpha to coverage where no API reaches it |
| `bw_gpu.c` | bus and engine baselines (numbers only, nothing judged) |
| `comp_gpu.c` | compressed colour and depth targets against uncompressed ones. Its header comment says what each output line means |
| `zconv_gpu.c` | the HAL's 16-bit Z lock (`hal32/d3d/zpass.c`, `SH_INT_ZCONV16_FP`) against `hal32/d3d/zconv.h` |
| `z24_gpu.c` | the 24-bit Z buffer with a scaled depth range of `docs/history/plans/z24.md`: kinds, the store rule, interpolation, polygon offset, the lean, the depth range, the fill rate |
| `run_gpu.c` | the commands below |

## Commands

| Command | What it runs | In `make hw-test` |
| --- | --- | --- |
| `smoke` | a vs_1_1 / ps_1_1 pair compiled by the backend draws a triangle, read back at BGRA8 and RGBA32F | yes |
| `fixtures [substring]` | every fixture program: pixel programs with their inputs from a generated vertex program (w = 1, so interpolation keeps them exact, and a fragment position input at the fixture's z, w = 1 only), vertex programs on one point whose outputs a generated pass-through pixel program writes out (clip distances read back as words), textures 2D, cube and volume, depth outputs into a Z32_FLOAT zeta buffer | yes |
| `ff` | the fixed-function suite: every program compiled, run, and the VP -> FP chains drawn as points | yes |
| `nv50 [-v] [first count]` | `test_nv50`'s programs, random ones included (the depth compare's lookups on depth textures, which `gpu3d_texture` binds as pitch-linear R32_FLOAT with the TSC's compare), and its linked vs_1_1 -> ps_1_4 pair at w = 1, 2 and 0.5 | yes |
| `msaa [1\|2\|4\|8] [a2c] [lut] [edge] [zprobe]` | multisampling: targets, sample positions, the resolve. Alpha to coverage with a pixel program's alpha outside [0, 1], with MULTISAMPLE_ENABLE 0 and at 1x (`a2c` alone, `lut` also writes COVERAGE_LUT). The viewport's edges under VIEW_VOLUME_CLIP_CTRL's settings, per sample, with the HAL's and gl/'s viewports, and the HAL's XYZRHW depths outside [0, 1] and at 1.0 (`edge` alone, also at 1x). `zprobe [n]` prints the depths and edges under every candidate setting | yes (without `lut`, `zprobe`) |
| `comp [4\|8] [render\|write2d\|exhaust\|stale\|zeta [single\|double] [z32\|z32s8]]` | colour and depth compression: compressed targets against uncompressed ones, read back only through the GPU | `render write2d exhaust stale`, `zeta single` |
| `zconv [check\|time]` | the 16-bit Z lock's conversion: a 1600x1200 Z32_FLOAT depth with every whole step, every rounding edge and the specials, sampled into an R16 target and compared pixel by pixel. `time` prints the pass and M2MF timings | `check` |
| `z24 [reg\|kinds\|store\|interp\|offset\|lean\|range\|fill] [kind=0x..] [fmt=0x..] [full] [mismatch]` | the probe of `docs/history/plans/z24.md` step 1: which Z24 kinds and formats draw at 1x to 8x, where Z sits in the word, the float-to-Z24 rule of draws and clears with the depth range scaled by 65535 g / (2^24 - 1), interpolation against the exact plane, POLYGON_OFFSET's unit, a second pass leaned by VIEWPORT_TRANSLATE_Z, DEPTH_RANGE and the depth clamp, the depth fill rate against Z32_FLOAT. Its header comment says what each part prints | no (probe) |
| `bw [z]` | clocks, 2D fill and copy rates, full-screen quads at 1x to 8x | no (numbers that move with host load) |
| `assume [exit\|cbound\|cube\|zerowins\|texmask\|texinf\|texwrap\|texraw]` | the model probes: an exit flag under a false predicate, `ld c[]` beyond the bound, cube major-axis division, `MUL_ZERO_WINS` in mul and mad, texture result masks, infinities and NaN in coordinates, WRAP, reads of texture results before the wait | no (probes) |
| `filter`, `tri`, `cube`, `tex2`, `rtcopy` | the probes that measured the bilinear and trilinear filter weights, the cube-face table and face clamping, the run-to-run stability of two filtered fetches, and the 2D-engine copy between block-linear and pitch-linear targets | no (probes) |

What the card showed through them (each finding with its date and
method is in `docs/hw/3d.md`):

- All 160 fixture programs of the time match the interpreter on the card,
  bit for bit as the simulator predicts, with block-linear colour targets
  and a Z32_FLOAT zeta buffer (kind 0x40), cube maps block-linear on PTE
  kind 0x74 (kind 0 traps LINEAR_MISMATCH) (`fixtures`, 2026-11-03).
- The fixed-function suite passes: 8110 checks, 0 failures (`ff`,
  2026-11-03). `test_nv50`'s programs: 3027 runs, 0 failures (`nv50`,
  2026-11-03). test_ff_nv50's 1103 VP -> FP chains drawn as points, none
  failing.
- The texture unit's filter weights (rounded to 1/256, the bilinear and
  volume rules of `backend/nv50/design.md` section 5) are modelled in
  the sampler (`weight_bits`) and the simulator (`tex_weight_bits`), which
  this runner sets.
- The simulator's model assumptions hold as measured (`assume`,
  2026-11-03): `ld c[]` bounds, cube normalisation and `MUL_ZERO_WINS`
  as assumed. An exit flag on a predicated instruction ends the program
  even when the predicate is false, which the simulator models.

## Debugging switches (environment)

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
  together with KILLDUMP.
- `FF_GPU_DUMP=n` dumps the first n failing fixed-function runs (inputs,
  textures, IR), and the code words into `build/ff-gpu-fail-N.words` for
  envydis.
- `NV50_DEBUG=1` turns on the core's debug log.
