# Testing

How the driver is tested, from unit tests on Linux to applications on a
real PC: what each level runs, what it needs, how to run it, and what a
pass looks like. It is for anyone changing the code. Building is in
[build.md](build.md), the host and the VM in
[environment.md](environment.md), the tools themselves in
[tools.md](tools.md). Figures marked "reference setup" were measured on
the project's own machines ([reference-setup.md](reference-setup.md));
a date in parentheses is the evidence.

Contents: 1. `make test`; 2. Card tests on Linux (2.1 preconditions, 2.2
`make hw-test`, 2.3 nv50tool, 2.4 the stress test, 2.5 shader-gpu, 2.6
gl-gpu, 2.7 gl-ref); 3. Guest test programs (3.1 output conventions, 3.2
the programs, 3.3 running them in the VM, 3.4 fresh install, 3.5
hands-on display tests on a PC); 4. Applications (4.1 SDK samples, 4.2
games, 4.3 benchmarks); 5. Golden images and references; 6. Reading the
evidence; 7. Bare metal.

| Level | Runs where | Entry point | Needs |
| --- | --- | --- | --- |
| Unit and integration tests, toolchain checks | Linux | `make test` | GCC, Python; Open Watcom and MinGW for their checks |
| Card tests | Linux, the card on vfio-pci | `make hw-test`, `build/nv50tool`, `build/shader-gpu`, `build/gl-gpu` | the card, the VM off |
| Guest test programs | the Windows 98 VM with the card passed through, or a PC | `ddtest`, `d3dtest`, `d3d8test`, `gltest`, `gdibench`, ... | `make win98`, the VM or the kit |
| Applications | the VM and the test PC | SDK samples, games, 3DMark | the guest, a person's eyes for sign-offs |

The convention at every level: a check prints one line, a failure says
FAIL, and a run passes with **0 failures**. Check counts grow as checks are
added, so a run is judged by its failure count and compared with the
previous run's line count, not with a fixed number. Caps follow passing
tests (rule 1): a feature is advertised only once a test of it passes.

## 1. `make test`

No hardware, no `ref/` needed. It builds everything (`make all`) and runs,
in this order:

1. `gen-stale`: the register-header generator's unit tests
   (`core/hw/gen/test_gen_regs.py`), then a fresh generation into
   `build/gen/` diffed against the committed `core/hw/*.h` ("core/hw/X is
   stale: run make gen" on a difference), and the GL entry table
   regenerated from `gl/gen/gl11.in`, `gl_impl.in` and `glext.in` into
   `build/gen-gl/` diffed against `gl/gen/gl_entries.[ch]` ("run make
   gen-gl").
2. Every test binary (every `test_*.c` of the directories below), each
   with `NV50_TRACE_DIR=build/traces`; each prints its checks and `ok`,
   or fails with a non-zero exit, which stops the run. What they cover is
   in each file's header comment; in short:
   - **core** (`core/tests/`, the MMIO-function core over the fake OS
     layer `fake_os.c`): `test_bios` (the VBIOS tables and init-script
     interpreter against a synthetic ROM and its committed nvbios
     listing; a card ROM's part when the ROM and nvbios are there),
     `test_bar3` (BAR3's split: the instance-memory carve-out and the
     VBIOS's VBE alias), `test_clk` (clock read paths, the VBIOS
     performance table of every image in `$VM_DIR`), `test_comptag`
     (compression tags), `test_ctxprog` (the generated context program),
     `test_cursor` (hardware cursor image conversion), `test_disp` (the
     display engine's push buffer and head timing maths), `test_edid`,
     `test_fifo` (instance memory, RAMHT, RAMFC, DMA objects, channel
     table, run list, decoded with rnndb; CHAN_DESTROY's bounded wait
     and the reclaim's teardown, the lock's holds on the fake's clock),
     `test_logring` (the VxD's log
     ring), `test_mmu` (page tables against rnndb's fields), `test_msaa`
     (the multisampling model against Mesa), `test_native` (the native
     display path behind the api.h calls), `test_owner` (buffers of a
     destroyed process), `test_chanown` (its channels: CHAN_OWN, the
     reclaim once the GPU is idle on them, a live owner's never touched),
     `test_screen` (SCREEN_GET/SCREEN_SET: what a report must be, when
     the display stops being Windows'), `test_scanout` (the CRTC start
     writes of the VBE modes), `test_settings`, `test_therm` (fan
     control), `test_trace` (records the core's register sequences for
     the golden traces), `test_vram` (the first-fit heap);
   - **integration** (`core/tests/sim/`, the real core over the simgpu
     device model, which was written from envytools' documentation
     without reading the core): `test_sim_bringup` (nv50tool's bring-up
     checks), `test_sim_faults` (deliberate errors through the interrupt
     paths), `test_sim_stress` (`nv50tool stress`, round-limited; prints
     its pushbuffer wraps);
   - **shader** (`shader/tests/`): `test_aps` (3DMark2001's Advanced
     Pixel Shader water through the back end), `test_asm` (the test
     assembler against Microsoft's token streams), `test_d3dtok` (token
     constants against MinGW's `d3d9types.h`), `test_ff` (fixed-function
     generators against an independent reference and Windows-recorded
     results; also the pixel generator's OpenGL fields: every operation
     at every pair of stage shifts, 1125 cases, and the two four-argument
     operations over every selector, 88 cases; GL 1.3's dot3: its case `test_gl_dot3`
     runs 972 cases of both functions on an OpenGL stage against the
     reference), `test_ffkeys` (also the
     digest of what 4200 Direct3D states compile to, recorded before the
     OpenGL key fields existed: a change of the generators for OpenGL must
     keep it; `ff_gl_vertex`'s canonical rules and the bad keys of
     `gl_light` and `tc_glgen`), `test_ff_nv50` (fixed function through
     the NV50 back end and the ISA simulator, including OpenGL's fog
     distance, lighting (88 vertices against GL 1.1 2.13.1: every light
     type, viewers, the spot's cone, the single colour, a long normal)
     and coordinate generation (72 vertices against 2.10.4 and the cube
     map extension)), `test_fixtures` (the hand-derived fixtures in
     `shader/tests/fixtures/`, README there), `test_internal` (the HAL's
     internal programs), `test_interp`, `test_ir`, `test_nv50` (key
     listings, direct-IR ops, 3000 random programs in the simulator),
     `test_nv50_fixtures`, `test_robust` (malformed streams and a fuzzer);
   - **pushbuf**: `test_pb`, `test_pb_nv50`, `test_g3d_cb`,
     `test_g3d_cb_update`, `test_g3d_tex` (the texture layout, TIC and
     TSC entries of `g3d_tex.c` against Mesa's nv50 restated, and GL's
     filter and wrap parameters);
   - **HAL pieces on Linux** (`hal32/tests/`): `test_hidx`, `test_hown`,
     `test_idx`, `test_legacy`, `test_lock` (the HAL lock with pthreads
     and fake hooks), `test_sb` (the state-block arena), `test_seh` (the
     exception handler's stage machine), `test_texconv`, `test_texmap`
     (texture.c's layouts, TIC and TSC words and zpass.c's depth entries,
     word for word against the outputs of the code before `g3d_tex.c`
     took them over, with their digests; `tex_old.h` is the old code),
     `test_vtx`, `test_zconv`;
   - **simgpu's own tests**: `test_simgpu_fifo`, `test_simgpu_gr`,
     `test_simgpu_mmio`, `test_simgpu_vm`;
   - **the OpenGL driver** (`gl/tests/`), over `fake.c`, an OS layer
     whose channel decodes every submission, carries out the 3D clears
     and the 2D blits on the buffers (pitch-linear, or block-linear in
     every tile mode, 1, 2 or 4 bytes a pixel, a slice of a 3D level
     included), M2MF's copies with POSITION_Z, every draw's vertex
     fetch (what each attribute delivers for each vertex), clears every
     sample of a multisampled target and the 2D engine's bilinear
     resolve: `test_gl_dxtc` (the S3TC codec against
     `gl/tests/dxtref.c`: the decoder on the documented cases and 10^5
     random blocks a format, the encoder's exactness on solid and
     two-colour blocks, its bounds on gradients, noise and partial
     blocks, determinism, the speed printed), `test_gl_dxtref` (the
     tests' reference decoder, the appendix's arithmetic and the card's
     measured decode, on the documented values), `test_gl_util` (the log formatter, sqrt, sin/cos and
     `gl_powf` without libm against libm), `test_gl_table` (the
     generated table against `gl/gen/gl11.in`, the stubs' error and log
     line, the strings, the log line of the first GL error of an entry),
     `test_gl_state` (initial values and errors through glGet, every
     emitter's methods, the stipple, logic operation, edge-flag and
     smoothing methods among them, context and drawable switches, glHint's log
     line), `test_gl_matrix` (the matrix entries against GL's formulas, GL 1.3's transposes,
     the stacks, the fixed-function vertex program in the interpreter),
     `test_gl_imm` (immediate mode for all ten primitive types, the ring
     layout, ffmap's keys), `test_gl_read` (glReadPixels in every colour
     format and type under the whole pack state and the transfer
     operations at BGRA8 and B5G6R5, depth and stencil, stencil as
     GL_BITMAP, the copy out; with the read-back buffer in system memory
     and without one), `test_gl_pixel` (the pixel core against a
     reference written from 3.6 and 4.3.2: the layout, every format and
     type both ways, the transfer operations and maps; the raster
     position, glBitmap, glDrawPixels, glCopyPixels and the depth and
     stencil rectangles over the fake channel; GL 1.2's packed types
     against a reference from tables 3.8-3.12, the image fields, the
     float parameters' rounding), `test_gl_attrib` (the
     field table against `struct gl_state`, every field and enable back
     from its own group's pop only, the stacks' limits and errors, the
     texture units, colour material, the methods sent again after a pop,
     the client stack, gl_drv_copy), `test_gl_teximage` (a picture in
     the colour buffer through glCopyTex* into the six storages at 32 and
     16 bpp by both paths, levels, sub-images, clipping by the drawable,
     1D, borders; glGetTexImage's formats, types and alignment;
     glGetTexLevelParameter, proxies, priorities, residency, the 1D
     enable; the 3D commands over the fake's 3D layout, their sizes,
     levels and errors; GL 1.3's generic compressed formats, the
     compressed commands' errors and queries; S3TC: the blocks in the
     fake's layout to 1x1, sub-images, both read-backs against
     `dxtref`, the level parameters, proxies, cube faces, the S3 names,
     1D/3D/bordered images stored as their base format, a list, the ARB
     names, the encoder's path and every error; GL 1.4's generated
     mipmaps after a sub-image over its footprint byte for byte the
     whole chain's in LA8, 3D, every S3TC storage, bordered images and
     cube faces, after every command that drops or outdates a face's
     record; the counts in `gl/design.md` 10), `test_gl_scenes`
     (every card scene through gl/ without a GL error; `core12/version`,
     `core13/version`, `core14/version` and `core14/get-all` also with
     every extension row off, `GL_OPT_CORE_ONLY`), `test_gl_tex` (texture names, every
     storage format from every client format and type, the unpack store
     and transfer through the pixel core, colour-index images, 1D
     textures, proxies, borders, sub-images, completeness, the
     environment's five modes on six base formats against GL 1.1's table
     3.11, the TIC/TSC entries, GL 1.3's `GL_CLAMP_TO_BORDER` with the
     border words of all six storages,
     `GL_CLAMP` with and without `GL_OPT_CLAMP_SPEC`, the TIC cache going
     round its 2048 entries, deferred frees, `gl_drv_share`, BGR/BGRA
     texels), `test_gl_arrays` (every array format and type of GL 1.1 by
     `glDrawArrays`, `glDrawElements` of the three index types and
     `glDrawRangeElements` against 2.8 and table 2.6;
     `glInterleavedArrays`, `glArrayElement`, the locked copies of
     `GL_EXT_compiled_vertex_array`, draws too large for the ring, the
     kick after `GL_KICK_WORDS`), `test_gl_mtex` (each texture unit's
     state, every pair of environment modes on every pair of base
     formats, `glClipPlane`), `test_gl_fog` (810 fragments against GL 1.1
     3.10's formulas on each fragment's own eye position;
     GL_NV_fog_distance's three modes), `test_gl_aniso`
     (`GL_TEXTURE_MAX_ANISOTROPY_EXT`, the TSC field for 1 to 16, the
     driver's forced level), `test_gl_combine` (26494 random combine
     environments on one and two units, combine4 and GL 1.3's dot3
     among them, against a reference written from the extensions' and
     1.3's text; Unreal Tournament's
     three environments; the LOD bias), `test_gl_texlod`
     (`GL_SGIS_texture_lod`, `GL_CLAMP_TO_EDGE`), `test_gl_light`
     (glLight, glLightModel, glMaterial, glColorMaterial; 948 lit
     vertices and 396 back colours against GL 1.1 2.13.1 in doubles,
     `GL_EXT_rescale_normal` and positions of any w among them; the
     two-sided keys and VERTEX_TWO_SIDE_ENABLE; under GL 1.2's
     separate specular colour both colours of every case and the
     state), `test_gl_texgen` (288
     vertices' coordinates against 2.10.4
     and 2.10.2; 60 fragments of a projected triangle), `test_gl_cube`
     (`GL_ARB_texture_cube_map`: 320 samples against the extension's
     face and texel table, `GL_TEXTURE_WRAP_R`), `test_gl_fsaa` (the
     driver's forced FSAA at 0, 2, 3, 4 and 8 at BGRA8 and B5G6R5:
     buffers, MULTISAMPLE_MODE, scissored clears read back after the
     resolve, the resolve against each pixel's mean within 1, depth as
     the mean and stencil as the centremost sample, the fallback to a
     lower level; a pixel format's samples at 2, 4, 8 beside the tab,
     `GL_SAMPLE_BUFFERS`/`GL_SAMPLES`, the methods each multisample
     state sends, the coverage masks, the clears' masks, the pops, a
     list, the fall back, forced FSAA invisible to GL), `test_gl_swap` (the front-buffer present at glFlush
     and glFinish, the swap interval), `test_gl_stat` (the statistics a
     context's last log lines give), `test_gl_swtnl` (the CPU vertex
     pipeline against the generated vertex program in the interpreter
     over random states, GL's text where the draw path has nothing to
     compare with, the clipping judged by sampling; `gl/design.md` 5 has
     what it compares and the record; the number of states is its
     argument, `build/gl/tests/test_gl_swtnl 60000`, 1500 by default),
     `test_gl_get` (every `glGet` and `glIsEnabled` name of the state
     tables of GL 1.1 to 1.4 from `gl/tests/gettab.h` up to the version
     in force, and 1.4's also by the extension rows that bring them, on a
     new context, a scan of every enum value for answers outside the
     table or of a later version, both under `GL_OPT_EXT_TEST` and as the
     guest has it, colour index and the accumulation buffer:
     `gl/design.md` 10 and 12; 255 names at 1.2, 275 at 1.3 (276 with
     `GL_MAX_TEXTURE_LOD_BIAS`, which `GL_EXT_texture_lod_bias` brings),
     298 at 1.4),
     `test_gl_pf` (the pixel formats' WGL attributes at both colours with and without the formats with samples and `GlMsFormats` 0, every criterion and the order of `wglChoosePixelFormatARB`, empty and NULL lists, NaN and out-of-range floats, the errors, the requests of NeHe 46, Soldier of Fortune II and the Serious Engine; 10512 checks with every format reported), `test_gl_select` (selection and feedback: hits, records, the name
     stack, every primitive type through clipping and culling, the
     feedback formats and tokens, polygon modes with edge flags, flat and
     back colours, the pixel tokens, overflow, errors), `test_gl_list`
     (display lists: the encoding, every generated saver's
     round trip, names, nesting, images, arrays, sharing, memory),
     `test_gl_eval` (random maps of every target and order against de
     Casteljau's construction, the meshes, the automatic normal,
     `glGetMap`).
     Extension tests run with
     `GL_OPT_EXT_TEST` where an extension's caps row is pending (rule 1),
     and check that its enums are refused without it.
3. The golden MMIO traces: `mmt2trace.py check core/tests/traces
   build/traces` ("mmt2trace: 6 golden traces match"), then the
   self-tests of `mmt2trace.py` and `nvapeek2dump.py`.
4. srccheck: every source tag in the golden traces names nouveau lines
   that do that access; runs only with `ref/linux`, else `srccheck: SKIP
   (no ref/linux; tools/gen/fetch-refs.sh)`.
5. `check_portable.py core shader pushbuf` (the Open Watcom subset by
   regex).
6. `extract-ctxprog.sh --check` (the context program regenerated byte for
   byte).
7. `tools/gen/tests/test_gen_tools.py` (the checkers' own tests),
   `check_version.py` (the release version, build.md "The version"),
   `tools/remote/test_shim.py` (the shim that runs the rcagent
   repository's client: arguments, exit code, the missing-client message;
   the client's own protocol test is that repository's `make test`) and
   `tools/linux/tests/test_glstrings.py` (glstrings.py on PE32 and PE32+
   files the test builds byte by byte: import, delay-import and export
   tables, a version resource, ASCII and UTF-16LE names, the filter's
   false positives, an overlay, a zip inside the image and one after it,
   a .pk3, a directory walk, the command line's Markdown, JSON and
   baseline; on a DLL linked by MinGW against opengl32 when
   `i686-w64-mingw32-gcc` is installed, "SKIP" otherwise; every PE32
   import table also read with `check_imports.py`'s parser and compared;
   files in `build/test_glstrings/`).
8. `make watcom-check` and `make mingw-check` (build.md; each prints SKIP
   when its compiler is missing).
9. `ddi_layout_check.sh --layout-only` (the DDI headers' compile-time
   layout checks under MinGW; "skipped" without MinGW).

It ends with **`all tests passed`**. With Watcom and MinGW installed there
is no SKIP line except srccheck's when `ref/linux` is absent. The
results on record of watcom-check and mingw-check: build.md
"Cross-checks".

`make test` before every commit; the cross-checks (`gen-check`,
`shader-hw-check`, `ddi-check`, `drv16-check`) when the generator, the
back end or the DDI headers change (build.md). A change to the core's
register sequences: `make gen-traces`, review the trace diff line by line,
commit the traces with the change.

## 2. Card tests on Linux

### 2.1 Preconditions

- The card bound to vfio-pci (`tools/vm/switch-gpu.sh vfio`), **the VM
  off**.
- A card nothing has used since the host booted, or one coming from a VM
  session (`nv50_core_open` resets the BAR registers a killed VxD leaves
  in VM mode) or from nouveau. After Linux-side display experiments or a
  crash, recover first (environment.md 4.5). Confirmation runs of a new
  card test are done on a card nothing has used since the host booted
  when possible.
- Access to `/dev/vfio/vfio` and `/dev/vfio/<group>`: root, or the
  `nvlegacy` group that `host-setup.sh` sets up.
- `RLIMIT_MEMLOCK` (`ulimit -l`) large enough for the pinned pages: a
  failing `VFIO_IOMMU_MAP_DMA` logs "pinned: MAP_DMA: ... (RLIMIT_MEMLOCK?)";
  raise the limit.
- `NV50_PCI=<domain:bus:dev.fn>` selects the device; by default the first
  NVIDIA VGA device bound to vfio-pci.
- `journalctl -kf` in a second terminal (AER and DMAR lines, environment.md
  4.3).

### 2.2 `make hw-test`

Builds `build/nv50tool`, `build/shader-gpu` and `build/gl-gpu` and runs
`tools/linux/hw-test.sh`, stopping at the first failure:

| Suite | Command | What |
| --- | --- | --- |
| card basics | `nv50tool info` | BOOT0, chipset, VRAM, BAR1 over VFIO |
| | `nv50tool vram-test` | 1 MiB written and read back through BAR1, no engines |
| channel teardown | `nv50tool hold-probe` | CHAN_DESTROY of a channel stuck on a semaphore acquire back within 300 ms with the core lock let go, the reclaim's teardown 10 s later with every hold under 250 ms, the next channel's `chan-test` and `fill-test` (2.3) |
| | `nv50tool destroy-probe` | CHAN_DESTROY with PGRAPH running the channel's 814 ms job: back within 300 ms, the channel destroyed by the reclaim once idle, the next channel's `chan-test` and `copy-test` (2.3) |
| shader smoke | `shader-gpu smoke` | a triangle from our vs_1_1/ps_1_1 at BGRA8 and RGBA32F |
| shader fixtures | `shader-gpu fixtures` | every shader fixture on the 3D engine against the interpreter and the simulator |
| fixed function | `shader-gpu ff` | the fixed-function suite and its linked VP -> FP chains |
| back end | `shader-gpu nv50` | test_nv50's direct-IR and 3000 random programs, the linked vs_1_1 -> ps_1_4 pair |
| multisampling | `shader-gpu msaa` | multisampling and the 2D resolve against the sample-table model; the viewport's edges per sample; alpha to coverage with a pixel program's alpha outside [0, 1] |
| colour compression | `shader-gpu comp render write2d exhaust stale` | colour compression tags |
| Z compression | `shader-gpu comp zeta single` | compressed Z32 / Z32_S8_X24 at 4x/8x in the mode the HAL uses (DOUBLE on Z32_S8_X24 traps: not run) |
| Z lock | `shader-gpu zconv check` | the HAL's 16-bit Z conversion on the card, pixel for pixel |
| OpenGL | `gl-gpu` | gl/ on the card: every scene group in every configuration (2.6) |
| multisample probe | `gl-gpu msprobe a2c a2one mask batch smooth points taa edge` | a pixel format's samples per sample, alpha to coverage's masks against `nv50_ms_a2c_mask`, the drawable's edges (2.6) |

It ends with **`hw tests passed`** (about 2 min with gl-gpu, reference
setup, 2026-11-15). `shader-gpu bw`, `zconv time` and `gl-gpu msprobe
time` and `taatime` stay out: they print numbers that move with host
load (`time` judges a ratio).
The multisample probe's run: 120 checks, `edge`'s 24 among them, 0 failures (card B, 2026-12-03). A new card test joins
`hw-test.sh` only after its first card run was clean.

On record (reference setup): the first gate run of the shader suites
(info, vram-test, smoke, fixtures, ff, nv50) took **22 s** (card A,
2026-11-03): fixtures 160 of 160 bit for bit, ff 8110 checks / 3394
program runs / 1103 linked chains, nv50 3027 runs plus 24 linked draws,
0 failures. Right after a VM session every suite passes (2026-11-08,
2026-11-10; fixtures 175 of 179 match, 4 skipped for fragment 1/w != 1).
With GL 1.4's depth compare in the generators: `nv50` 3051 program
runs plus 24 linked draws, 0 failures (card B, 2026-11-26), and
`shader-gpu ff` 82397 checks, 0 failures, no `RT_FAULT` line in the kernel's log
(card B, 2026-11-30). With transparency antialiasing's sharpened alpha
(`a2c.c`, derivatives as `quadop`): `fixtures` 281 cases (189 programs
on the card, 13 skipped as before), `ff` 89880 checks, `nv50` 3051 runs,
0 failures (card B, 2026-12-02). At `GL_VERSION` 1.4.0 with four texture units,
`gl-gpu` without arguments (`g3d3d`, `gdxt`,
`gdepth` with its deliberate traps, `ggenmip` with its refused RG8
chain, then every group in every configuration, gl-gpu's two-unit
configuration among them) 38351 checks, 0 failures (card B, 2026-11-30,
with the read-back buffer in system memory and the `genmip/footprint`
scene of 2.6; the core's `[E]` lines are only those of the two probes'
deliberate traps). With transparency antialiasing's seven
configurations and the `taa` group: 40555 checks, 0 failures, and the
multisample probe 96 (card B, 2026-12-01). With the eleven
configurations of 2.6 (the sharpened alpha the default) 41749 checks,
0 failures, the multisample probe 96 (card B, 2026-12-02), and with
`cube/mip-levels` 41781 checks, 0 failures (card B, 2026-12-03). The run takes 204 s with gl-gpu's
copies kept off glibc's `rep movsb` (2.6) and 244 s with it, back to
back (card B, 2026-11-28).

### 2.3 nv50tool

`build/nv50tool [--force] COMMAND ...`; `NV50_DEBUG=1` turns on debug
logging (everything the core logs goes to stderr). The command list is the
header comment of `tools/linux/nv50tool.c` and its usage line.

| Command | What | Writes to the card |
| --- | --- | --- |
| `info` | open the card, print BOOT0, chipset, VRAM, BAR1 | no |
| `peek <off> [n]` | read n BAR0 registers | no |
| `poke <off> <val> [<off> <val>]...` | write registers, the pairs in order in one open of the card (one open takes about 2 s) | yes; only for a step a nouveau line or an envytools document backs, written down |
| `dump <file>` | the PMC, PBUS, PFIFO, PTIMER, PFB, PGRAPH, PDISPLAY ranges in the format of the nouveau dumps in `ref/dumps/` | no |
| `rom <file>` | the 64 KB VBIOS shadow at PROM (environment.md 5.8) | no |
| `clocks [--rom f]` | the PLLs as set and the VBIOS performance levels | no |
| `therm [auto\|fixed N\|vbios] [s]` | the fan control of `core/therm.c` over VFIO for s seconds, the PWM put back as found at the end | yes |
| `vram-test` | heap allocation, 1 MiB written and read back through BAR1 | VRAM only |
| `vbe-fb` | where the VBE modes' PhysBasePtr (BAR3 + 16 MiB) points before and after `init`: 4096 words at six offsets against BAR1 and, where the carve-out reaches past BAR3 + 16 MiB (a core without the VBE alias), against instance memory through the PRAMIN window; a last line per pass says whether BAR3 + 16 MiB is VRAM 0 at all six (docs/hw/display.md "Framebuffer address"). Expected: 4096 of 4096 words equal BAR1's at all six offsets, the same before `init`, each pass ending "BAR3 + 16 MiB is VRAM 0 at 6 of 6 offsets"; its Windows-side twin is `LFBTEST` in a full-screen DOS box under the driver (section 3.2) | reads only; runs `init` |
| `storm-state` | test only: leaves the card as the frozen boot's reproduction found it (a BAR fault pending, PMC_INTR_EN = 1, the BARs in VM mode, no fini), for `tools/vm/poststate.py` and a VM start (docs/hw/display.md "What survives the VM's POST"); undo with any command that runs to its end, soon: the host's line has no handler | yes |
| `init` | full bring-up through PGRAPH (`nv50_core_init`), a summary | yes |
| `chan-test` | init, a channel, M2MF/2D/3D bound, three fence round trips | yes |
| `fill-test` | init, a 2D solid rectangle into a 256x64 A8R8G8B8 buffer, every pixel read back | yes |
| `copy-test` | init, 200704 bytes through M2MF in two chunks, compared | yes |
| `sysmem-test` | init, M2MF through pinned host memory and a pushbuffer segment fetched from host memory | yes |
| `hold-probe` | the core lock's hold times (the VxD holds it with interrupts off): `nv50_core_init`, a channel created, fenced and destroyed; a channel stuck on a semaphore acquire nothing releases (a tail of NOPs behind it) destroyed through CHAN_DESTROY's path and reaped every 0.5 s until the reclaim tears it down, a channel created and fenced beside it; then the next channel's `chan-test` and `fill-test`; exit 1 past the bounds of 2.2. Results: `docs/hw/bringup.md` "Channel teardown" | yes |
| `destroy-probe` | a channel destroyed (CHAN_DESTROY's path) 20 ms after the kick of about 800 ms of M2MF copies with no fence waited for: whether the job's last write (a 3D query release into a buffer that outlives the channel) lands before or after CHAN_DESTROY returns, whether PGRAPH traps, the reclaim's destroy, then the next channel's `chan-test` and `copy-test`; exit 1 past the bounds of 2.2. Results: `docs/hw/bringup.md` "Channel teardown" | yes |
| `stress [seconds] [seed] [faults]` | the stress test (2.4) | yes |
| `bios-trace [--rom f]` | dry run of the VBIOS POST scripts, a nouveau-style trace on stderr; with `--rom` no card is needed | no |
| `post [--force]` | the VBIOS init tables and DCB display scripts as nouveau runs them at device init, only when CR00/CR1A say the card was never POSTed; `--force` runs them anyway | yes |
| `disp-probe [--save prefix]` | DCB outputs, connectors, EDID over our I2C (`--save` writes each port's EDID) | DAC load detection |
| `disp-state` | PDISPLAY status and the core method mirror | no |
| `disp-init [--dump f] [--hold s]` | brings up the EVO core channel (also the recovery of environment.md 4.5) | yes |
| `disp-ports` | init, then what is on each port (API 9) | yes |
| `disp-set ...` | a native mode with a test pattern, scaling, LUT, cursor, a second head (options in the usage line; beside them `--out2 N[,M]`, `--mode2 WxH` and `--scale2 m` for the second head, `--flip-test N` for N timed base flips on every head up) | yes |
| `native-set ...` | the VxD's own display sequence through the api.h calls: `--primary 1\|2`, `--secondary on\|off`, `--scale1 m`, `--scale2 m`, `--refresh N\|optimal`, `--src WxH`, `--bpp`, `--hold s`, `--identify S` (DISP_IDENTIFY for S seconds of the hold), `--then-primary N` (a second MODE_SET with that primary), `--release leave\|fini\|full`. The one-head `--outputs` of API 7 is gone (API 9's ports) | yes |
| `disp-reset` | nouveau's PDISPLAY reset alone (the POST's 0x3c3 sequence: VPLLs parked, PMC_ENABLE bit 30 off for 10 ms), the state before, 0x610200/0x610030/0x6194e8/0x610010 after; it frees a core channel busy for good, but a mode set after it fails until a POST (card B, 2026-11-18: docs/hw/display.md), so run it last in a session | yes |

**The display recovery's test hooks** (`core/disp/disp.h`
`nv50_disp_hooks`, `core/disp/design.md`), with `disp-set` and
`native-set`: `--fail-init N` (the init fails after step N: 1 memory, 2
the registers, 3 the core channel), `--skip-super N` (the next N
supervisor requests dropped: a lost interrupt; at stage 1 it makes the
engine busy for good, so only as a session's last test), `--fail-set N`
(the next N mode sets fail before they push: on a healthy engine 2
ends in the safe set, 3 in give-up B), `--early-take` (the next core init takes
its first idle read as up, nouveau's wait: after a DOS box's re-take
about every second set dies), `--stick-intr` (the next supervisor
request left unacked: the storm guard trips, the rest is polled),
`--fallback 0|1|2` (the mode set's give-up B: re-init and LEAVE, the old
FULL release, LEAVE without the re-init). The tool's own beside them:
`--fail-init-count N` (`--fail-init` fails the next N inits only; without
it every init of the run fails and the ladder ends in its give-up, with
1 it is the VxD's `DispTest` kind 3) and `--skip-super-at 2|3` (the
request of that stage of the run's first mode set is dropped: a watcher
thread arms `--skip-super 1` when the stage before it has run; a lost
stage 2 or 3 is recoverable, a lost stage 1 is not), `--cycles N` (fini
+ init and the set, N times in one process) and `--keep` (the channel
left running at exit, so the picture stays).

**The same switches in the VM and on a PC** are DWORDs under
`HKLM\Software\nvlegacy\nv50` (in the VM `tools/vm/nvreg.sh NAME
VALUE|del` sets them through rcagent; the kit has `.REG` files for the
ones a user may need). Every DWORD the VxD reads is listed in
`vxd/design.md` section 7 "Registry switches"; the test-related ones:

| Value | Read | What |
| --- | --- | --- |
| `DispTest` | every MODE_SET | kind << 8 \| count, armed once per value (the same value again does nothing; delete it after the test: it arms again at the first mode set of the next boot): kind 1 `fail_set`, 2 `early_take`, 3 `fail_init` at step count (1-3) for one init, 4 `skip_super`, 5 `stick_intr`, 6 the storm guard's count x 1000 passes. Each arming is a `disp: DispTest ... TEST HOOK armed` line |
| `DispFallback` | every time | 0, 1 or 2 as `--fallback` |
| `RescanTest` | every `DISP_RESCAN` | port 2's DAC load test answers its value, so a machine without a second screen can test hotplug: with 1 the next rescan (`NVSET rescan`, or the GeForce tab shown) finds "a screen without EDID" on port 2 and, with the second screen on, nv50.drv sets the mode again with head 1 on DAC2 (`settings: the screens changed`, `MODE_SET -> 0 ... secondary port 2`); the value deleted, `NVSET secondary off`, `NVSET rescan` (the DAC's own answer: nothing) and `NVSET secondary on` take it away again. Run in the VM from both the tab and nvset, with two DOS box round trips with head 1 up in between, every MODE_SET 0 (2026-11-18, and with the rescan's DDC rule 2026-12-04); nvset's lines are in the debugcon log (`nvset:`), the tab's too (`nv50cpl: rescan:`) |
| `EdidTest` | every `DISP_RESCAN` | 1: every port's EDID read once more through the core's DDC code and logged (`native: port N (i2c ...): EDID ...` or `no EDID`) with the rescan's address probe (`EdidTest: port N: address 0x50 acknowledged` or `not acknowledged`), the primary's too, also on the VBE path (the ports probed first); `NVSET rescan` triggers it. A probe's look at what the DDC lines answer at a given moment. Delete it afterwards |
| `GammaDeathReset` | when a program ends (the death of a process that owned buffers, the end or last buffer of the program whose ramp the gamma rule keeps) | 0: the VxD does not put the identity ramp back then (`gamma: GammaDeathReset 0: TEST HOOK`), so `gammatest crash` shows what Windows itself does after a killed program. gammatest reads the value and reports instead of judging. Delete it afterwards |
| `MiniVDD` | when Windows starts | 0: nothing is registered with the VDD (`vxd/minivdd.c`, `vxd/design.md`): the DOS box as Windows handles it without a mini-VDD. Kit: `MINIVDD0.REG`, `MINIVDD1.REG` (the four mini-VDD values deleted: the defaults) |
| `DosSecond` | every MODE_SET | a second screen in a full-screen DOS box: 1 the same picture, its output put onto head 0 before the VBIOS's mode set; 0 dark |
| `DosFlip` | every MODE_SET | 1: a DOS program's display start in a VBE mode written as one; 0: the VBIOS's three writes. Kit: `DOSFLIP0.REG` |
| `DosRetrace` | every MODE_SET | 1: port 3DAh's retrace bit lasts 15 lines in such a program, by CR11; 0: as the VBIOS set it; needs `DosFlip`. Kit: `DOSRETR0.REG` |
| `LfbWC` | when the VxD loads | 0: the VBE modes' linear framebuffer, BAR3's upper 16 MiB, stays uncached; else MTRR.VXD is asked for write-combining over it and, where it refuses (the VM, the test PC), the PAT bit is set on the VxD's mapping of it, which is the DOS program's too (`bar3: ...` lines, then the CPU's memory types, `mtrr: ...`). `VBEPACE`'s phase `m` shows it: 0.8 ns a byte against 42 in the VM. Kit: `LFBWC0.REG`, `LFBWC1.REG` |
| `DosFlipTest` | at a MODE_SET | a test hook (`vxd/minivdd.c` `flip_test_window`): it splits the display start's two halves 40 us apart while the line counter is inside a window that moves every 4 s (1: 64 lines through the whole raster; n >= 16: 8 lines from line n on, over 64 lines), each window a `TEST HOOK` log line, to find on a screen the line on which the display takes the start: under `VBEPACE 40 vf` the frames from a wrong start come many times a second while the window holds it. Delete it afterwards |
| `LogTo` | when the VxD loads | the log's targets (environment.md 5.9) |

A DOS box round trip applies a change of the three `Dos*` values; one
`minivdd: DosSecond ..., DosFlip ..., DosRetrace ...` line says so.

**A failed start on purpose** (`docs/ddi/runtime.md` 12). nv50.drv
reads `StartTest` under `[display]` in SYSTEM.INI at DriverInit: 1
DriverInit fails at its end, 2 Enable fails before its mode set, 3
GET_INFO's API version counts as another (the start of a kit whose
files do not match). Every start fails while the key is there: set it
with `iniset` (`INISET C:\WINDOWS\SYSTEM.INI display StartTest 2`, then
a restart) and delete it in the failed boot (`... StartTest -`), where
Windows runs vga.drv and rcagent answers. A native set that fails at
the start is `DispTest` 0x0103 (rung 0, rung 1 and the safe set fail,
give-up B) with a desktop the VBIOS does not list (1920x1080), which
leaves the VBE fallback nothing to set. Windows' message box comes up
before the shell: QEMU's keys (`vmctl.py keys`) reach neither it nor a
Start menu in that boot, rcagent's do (`rcremote keys ret` answers it),
and `rcremote shutdown` ends the boot. `tools/vm/regsnap.sh` takes the
registry and the INI files before and after each boot (the VM off).
What to look for: nv50.drv's `start: FAILED ...` line, the VxD's
`start: nv50.drv's start FAILED: ... (recorded: StartFails N)`, at the
next boot the VxD's record at load and `nvlog`'s first lines (`the last
failed start: ...`), and after the 16-colour answers the VxD's `start:
REPAIR:` (the first failure) or `STAYS ON vga.drv` (the second in a
row, `vxd/design.md` 6).

**What to look for in the VxD's log in a DOS box test**: `minivdd: VDD
400: dispatch table at ..., 62 entries; 12 function(s) registered` at
the start; at every switch to full screen `minivdd: PRE_HIRES_TO_VGA:
display released for the VBIOS before its mode set (0)` and, at each of
the four switch calls, who drives what (`DAC a b c SOR d e`: the armed
owners, bit 0 head 0, bit 1 head 1); for a DOS program in a VBE mode
`minivdd: flip: vm ... set VBE mode ...` and at its end four lines: the
starts written as one, the ones written late and the longest wait for
CR35; where the raster was at each start and how many came through INT
10h 4F07h (by BL) or without (the protected-mode interface); the times
from one start to the next (one frame, two frames); the starts by value
with their counts, how many repeated the one before or left the order
first seen; then the VBIOS's writes as trapped. `VBEPACE`'s phase `m`
gives the linear framebuffer's speed in ns a byte; its phase `c` writes
CR0C/CR0D alone (two starts written late, then `its low bytes are
written at once`, and held again when a phase with CR35 follows).
`tools/vm/dosbox-rt.sh` counts the releases; `DOSBOX_PICTURE=0` runs it
on a card without a screen. `VBEPACE` (tools.md) in a full-screen box
measures the trap's cost (phase f's call length and phase v's "a 3D4h
write and 3D5h read", with `DosFlip` 1 and 0); in the VM its return to
the window can end in the VM's own fault at C000:FFFF (environment.md
5.7).

`--force` (anywhere on the line): `init` and the tests normally refuse,
before writing anything, unless the card is chipset 0x92 with a 0x1540
unit mask the committed context program accepts (`nv50_core_check`).
`--force` logs the mismatch and brings up MC, FB, MMU, BARs and PFIFO
anyway; PGRAPH init still refuses. Use it only for a stated reason and
record the reason. For `post`, `--force` runs the POST over a POSTed card.

**Bring-up one command at a time.** Nothing that writes to the card runs
unattended or in a loop until the stress test is the thing being run.
Read each output, then decide; stop at the first failure; after each step
that passes, `nv50tool dump` and diff against the nouveau dump of the
same state where one exists (rule 5; the reference dumps and trace come
before our code, docs/hw/). The expected lines on a GTS 250 (card A, the
first run on the card, kernel log clean, 2026-11-01):

    NV50_DEBUG=1 build/nv50tool info        # chipset NV92, VRAM 1024 MB (usable 1022), BAR1 256 MB, exit 0
    NV50_DEBUG=1 build/nv50tool vram-test   # 1 MiB at VRAM 0x1000000 through linear BAR1, 0 mismatches
    NV50_DEBUG=1 build/nv50tool init        # instmem 32 MiB at the top (the last 1 MiB left to the VBIOS), ctxprog 259 words, context 66700 bytes
    NV50_DEBUG=1 build/nv50tool chan-test   # M2MF 5039 / 2D 502d / 3D 8297 on subchannels 0/1/2, fences 1-3
    NV50_DEBUG=1 build/nv50tool fill-test   # rect (16,8)-(200,40) in 256x64, 0 wrong pixels
    NV50_DEBUG=1 build/nv50tool copy-test   # 0 wrong words, no DMAOBJ_LIMIT fault

Every fence wait has a timeout that logs PFIFO and PGRAPH state first
(rule 7, `nv50_dump_hang_state`); keep that output with any finding.
Rule 6 holds for anything done by hand too: the first 256 KiB and the
last 1 MiB of VRAM belong to the VBIOS.

### 2.4 The stress test and the 1 h criterion

`nv50tool stress [seconds=60] [seed=1] [faults=1]` (docs/design.md test
levels, "Core": fills, blits, memory copies, fence stress, map/unmap,
deliberately broken pushbuffers; 1 hour without a hang, traps reset only
the channel). Three worker channels run at once, each with its own
3D/2D/M2MF state and so its own PGRAPH context; every operation (2D fills,
2D blits, M2MF copies at byte offsets, bursts of fence-only submissions)
is also applied to a CPU reference copy and compared through BAR1 after
each round's fences. The last worker keeps a small ring (4 KiB
pushbuffer, 16 IB entries) for the whole run, so pushbuffer and IB wraps
happen all the time. Churn: buffers freed and reallocated (VA reuse, TLB
flushes), the other workers' channels destroyed and recreated. With
`faults` 1, between rounds on short-lived channels of their own: a method
to an empty subchannel (CACHE_ERROR, the channel continues), an invalid
command word (DMA_PUSHER, the channel is killed), an M2MF write to an
unmapped VA (VM fault and PGRAPH trap, the channel continues). It stops at
the first wrong pixel or byte, missed fence or failed submission.

The criterion is met with `nv50tool stress 3600 3 1` (card A, 2026-11-01):
36404 rounds, 123733 fills, 123002 blits, 122773 M2MF copies, 122803
fence bursts (2028957 fences), 30719 full verifications (1221 Mpx drawn,
3849 MB copied), 6266 wraps of the 4 KiB ring with 15154 waits for the
GPU, 1138 channel re-creates, 2275 buffer re-allocations, 1517 injected
faults (506 CACHE_ERROR, 506 DMA_PUSHER, 505 M2MF VM faults) each handled
as intended, exit 0, no DMAR or AER line. The only error lines are the
faults' own logs.

### 2.5 shader-gpu

`build/shader-gpu COMMAND` runs the compiler's programs on the 3D engine
(`shader/tests/gpu/README.md`):

| Command | What |
| --- | --- |
| `smoke` | a first triangle |
| `fixtures` | every fixture program |
| `ff` | fixed-function suite and chains |
| `nv50 [-v] [first count]` | test_nv50's programs; `nv50 link` the linked pair |
| `filter`, `cube`, `tri` | probes of filtering weights, cube faces, volume textures |
| `assume [exit\|cbound\|cube\|zerowins\|texmask\|texinf\|texwrap\|texraw]` | the ISA simulator's model assumptions, measured |
| `rtcopy` | the 2D engine's block-linear <-> pitch copies |
| `msaa [2\|4\|8]` | multisampling; `msaa [1\|2\|4\|8] edge` the viewport's edges alone |
| `bw` | bandwidth baseline: clocks, 2D fill and copy GB/s, full-screen quads at 1x-8x (numbers only) |
| `comp [4\|8] [render\|write2d\|exhaust\|stale]`, `comp zeta single\|double` | compression |
| `zconv [check\|time]` | the 16-bit Z conversion |

Debugging switches (environment): `GPU3D_TRACE=1`, `GPU3D_CODE_RING=bytes`,
`GPU3D_CODE_START=vp,fp`, `NV50_GPU_POISON=v` with
`NV50_GPU_POISON_REG=n`, `NV50_GPU_TEXDUMP=1`, `NV50_GPU_KILLDUMP=1`,
`NV50_GPU_INSERT=w0:w1,...`, `FF_GPU_DUMP=n` (failing runs' code words in
`build/ff-gpu-fail-N.words` for envydis), `FF_VERBOSE`, `TRI_DUMP`,
`TRI_VERBOSE`, `NV50_DEBUG`. Pitfall on the card: registers keep what
earlier programs, even earlier processes, left in them, so a test that
expects a leftover-free register file can pass by accident (2026-11-03).

### 2.6 gl-gpu

`build/gl-gpu [group|group/name ...]` runs the OpenGL driver `gl/` on the
card through the in-process core (`gl/design.md`): the conformance scenes
of `gl/tests/scenes.c` and `gl/tests/scenes_*.c` (the files `gltest` runs
in the guest, 3.2; how they are split and reset: `gl/design.md` 10),
each a small picture read back with glReadPixels and compared with a
model of GL's rules the scene computes (pixel centres, window row 0 the
lowest, the provoking vertex, facing, the fill rule, colour
quantisation). gl-gpu opens the GL with `GL_OPT_EXT_TEST`, so the rows
of `gl/caps.c` still pending work (rule 1), and the version built is in
force (`gl/design.md` 9); a scene of a later version prints "not
offered" and judges nothing; a scene whose entry is missing says FAIL.
Every group's model also passes on the host's Mesa (2.7). A run without
arguments starts with `g3d3d`, the 3D texture storage probe
(`tools/linux/README.md`; `build/gl-gpu g3d3d [fmt=F] [path=P] [size=N]
[deep] [srclayer]` alone; its facts are in `docs/hw/3d.md`), then
`gdxt`, the S3TC storage probe (`build/gl-gpu gdxt [fmt=F] [path=P]
[size=N] [tables] [dump=DIR]` alone; `docs/hw/3d.md` "Formats"), then
`gdepth`, the depth texture and compare probe (`build/gl-gpu gdepth
[part=P]` alone, the parts `coords`, `nearest`, `swizzle`, `funcs`,
`linear`, `border`, `clamp`, `off`, `1d`, `level`, `copy`; 54 checks;
its `nearest` part samples through the ZF32 TIC on colour kinds on
purpose, so the core logs TRAP_TEXTURE STORAGE_TYPE_MISMATCH lines there
and the probe counts them; `docs/hw/3d.md` "Depth compare",
`docs/hw/2d.md` "Formats and conversions"), then `ggenmip`, the 2D
engine's 2:1 reduction probe of mipmap generation (`build/gl-gpu
ggenmip [fmt=F] [mode=M] [time]` alone; 74 checks; its RG8 chain is
refused by the engine on purpose, so the core logs two DATA_ERROR
INVALID_ENUM lines there; `docs/hw/2d.md` "Stretched blits").

**Configurations.** No argument runs every group in three configurations
(64x48 and 67x53 BGRA8 with depth 24 / stencil 8 asked, 67x53 B5G6R5
with depth 16), then `present` (the copy out to a pitch-linear surface),
then `tex/wrap` once more with the GL opened under `GL_OPT_CLAMP_SPEC`
(gl32's `GlClampSpec`: the border colour blended in at GL_CLAMP's
edges), then `aniso` and `s3tc` in a fourth configuration, "64x48 bgra8 d24s8
aniso forced 16", whose `gl_os.aniso` answers 16 and whose models take
it (`gls.aniso_force`; `s3tc` there is anisotropy on the S3TC storages),
then `tex4`, `mtex` and `tex14/crossbar` once more with the GL opened at
two texture units ("64x48 bgra8 d24s8 GlTexUnits 2", `gl_os.tex_units`
2 as gl32's `GlTexUnits`: `tex4/units` judges the refusals at two
units, the four-unit scenes say "not offered"),
then every group in six forced-FSAA
configurations, "64x48 bgra8 d24s8 fsaa forced Nx" and "67x53 b5g6r5 d16
fsaa forced Nx" for N = 2, 4, 8, `gl_os.fsaa` answering N, then every
group in seven configurations of a pixel format's samples, "64x48 bgra8
d24s8 msaa Nx" and "67x53 b5g6r5 d16 msaa Nx" for N = 2, 4, 8 and "64x48
bgra8 d24s8 msaa 2x, forced 8x" (the format's samples beside the tab's
level), with `gls.app_ms` from `gl_drv_drawable_app_ms`, then the groups
`taa`, `basic`, `attrib`, `pixel` and `depth` in eleven configurations
of transparency antialiasing (`gl_os.taa` answering 1, `gls.taa` 1):
the default variant (the alpha sharpened by its derivatives) at forced
2x (not taken: the plain test), 4x, 8x and 4x B5G6R5, on a pixel
format's 4x and at 1x, the plain alpha (`gl_os.taa_variant` 2) at
forced 4x, 8x and 4x B5G6R5, and TaaVariant 3's constant widths 4 (at
4x) and 8 (at 8x). The models take the alpha `nv50_taa_sharp_alpha8`
gives and the written alpha sharpened. Named groups
run the same way, the extra configurations only when `tex`, `aniso`,
`s3tc`, `tex4`, `mtex`, `tex14`, `fsaa`, `msaa` or `taa` is among them; `build/gl-gpu fsaa:N [group
...]` runs one FSAA level only, `msaa:N [group ...]` one format level,
and `msprobe [N] [part]` only the multisample probe (`a2c`, `a2one`,
`mask`, `batch`, `smooth`, `points`, `time`, `taa`, `edge`, and `taatime` only
when named: `docs/hw/3d.md` "In OpenGL"); `gmtime` times GL 1.4's mipmap generation through gl/ (images
and two 16 x 16 sub-images of 256, 512 and 1024 a side in RGBA8, LA8,
DXT5 and RGB DXT1, with and without `GL_GENERATE_MIPMAP`, to `glFinish`:
the first sub-image after an S3TC image makes the whole chain, the
second its footprint, `gl/design.md` 5 "Mipmap generation"; info lines
only); `texspeed` times texture uploads (`gl/tests/scenes_texspeed.c`,
the code `gltest texspeed` runs in the guest: images of 256 to 2048 a
side into RGBA8, RGB8, L8, RGB DXT1 and raw DXT5 blocks, new and again,
a 724 x 724 sub-image, 128 new 256 x 256 textures with their levels; info
lines only); `readspeed` times read-backs from a 512 x 512 drawable
(`gl/tests/scenes_readspeed.c`, the code `gltest readspeed` runs in the
guest: `glReadPixels` of 64 to 512 a side of depths as bytes, shorts and
floats, of RGBA bytes and of stencil indices, `glCopyTexSubImage2D` of
256 x 256 into RGBA8, ALPHA8 and LUMINANCE8, `glGetTexImage`, and the
step Paul's Projects' shadow-map demo makes once a frame on its 8-bit
path; info lines only). gl-gpu runs itself once more at its start with glibc's
`rep movsb` and `rep stosb` thresholds out of reach (`GLIBC_TUNABLES`):
on the uncached BAR1 of vfio-pci they move a byte at a time
(`docs/hw/card.md` "BAR1 write-combining"). Its times are the uncached
BAR1's, not the guest's. Under a forced FSAA the models cover each sample at
core/msaa.h's positions (`gls.ms`: triangles, rectangles, lines as GL
1.3's multisample rectangles, clip planes, the fog floor; varyings at the
pixel's centre; a textured triangle's pixels whose samples reach past an
edge not judged) and compare each pixel with the mean of its samples
within the resolve's rounding.

**Groups:**

- `core12` (1.2.1 2.8, 3.3, 3.4, 6.1.11, table 6.25): `range-max` (one
  `glDrawRangeElements` of exactly `GL_MAX_ELEMENTS_VERTICES` vertices
  and `GL_MAX_ELEMENTS_INDICES` indices as one-pixel quads in layers,
  both index types), `ranges` (the smooth names are GL 1.1's, the aliased
  maxima at least the smooth ones), `version` (`GL_VERSION`'s form, the
  version named in force, every 1.2 feature reached with no extension
  name). `basic/errors` takes every `GL_VERSION` `caps.c` can name.
- `basic`: `fresh` first (a new drawable's contents before any clear,
  colour 0, depth 1, stencil 0, and a `GL_LEQUAL` quad at window depth 0
  on it, judged only as the first scene on its drawable), clears,
  viewport, scissor, points, lines, the polygon primitives, smooth and
  flat shading, culling, pixel centres, the fill rule, dither, errors
  (the `GL_EXTENSIONS` string up to 511 bytes), `flat-clip` (GL_FLAT with
  a colour at every vertex: the six polygon primitives enlarged 40 and
  3000 times about the drawable's middle, then a fan and a strip on a
  floor under glFrustum with vertices behind the eye, and the fan once
  more in one colour; the model clips at the near plane).
- `xform`: ortho, frustum, transforms, the stacks, depth range, clipping,
  an 8192 viewport, polygon offset; `vertex-w` (glVertex4 and an array of
  four components: perspective by w, lit by a point and a spot light at
  x / w).
- `raster`: alpha, blending, depth, colour mask, stencil, polygon mode.
- `read`: formats, types, alignments, clipping; `depth` (scissored depth
  clears and drawn depths read as floats with the y flip, the seven
  element types under four pack alignments against table 4.7, clipping,
  a read inside a frame as Quake III's flares do, errors; the drawn
  depths' largest distance from their plane printed in units of 2^-24),
  `stencil` (clears and stencil operations as bytes, the seven types,
  clipping, Quake III's `r_measureOverdraw` count; without stencil bits
  GL_INVALID_OPERATION), `types` (colours in every type, table 4.7),
  `transfer` (colour scale, bias and maps, depth scale and bias, the
  stencil shift, offset and map on what is read), `stencil-bitmap`
  (stencil indices as GL_BITMAP in both bit orders from a bit offset).
- `select`: `hits`, `names`, `depth`, `clip`, `cull`, `polymode` (the
  polygon mode plays no part), `overflow`, `rpos` (a valid raster
  position is a hit), `prims` (all ten types), `arrays`, `pick` (picking
  as NeHe lesson 32 does it, under `gluPickMatrix`'s matrix), `errors`,
  `clear` (glClear clears nothing in the mode); `feedback`: `formats` (the
  five), `tokens`, `reset` (GL_LINE_RESET_TOKEN), `passthrough`,
  `overflow`, `polygons`, `clip`, `cull`, `flat`, `flat-lines`,
  `twoside`, `polymode`, `edgeflag`, `pixels`, `arrays`, `errors`,
  `render` (back to GL_RENDER, a picture), `clear`. Both are judged from the
  buffers, and `test_gl_scenes` judges them on the host too (all but
  `feedback/render`).
- `stipple`: `polygon`, `polygon-anchor` (anchored to the window),
  `line`, `line-strip`, `line-factor`, `line-polymode` (the counter in
  polygon mode GL_LINE); `logicop`: `ops` (the sixteen operations at both
  depths), `dither`; `edgeflag`: `triangles`, `quads`, `polygon`,
  `arrays`; `wide`: `lines`, `points`, `smooth-lines`, `smooth-points`
  (coverage sums within a tolerance), `smooth-polygons`;
  `stencil/clear-mask` (a clear under a partial stencil write mask). The
  hardware facts these measure are `docs/hw/3d.md` "Stipples, logic
  operations, edge flags, wide and smooth primitives".
- `spec` (GL 1.2's separate specular colour, or its `EXT` name):
  `separate`, `single`, `two-side`, `fog`, `flat`, `color-material`,
  `state`, against the lighting model split into the two colours:
  textured lit cells (the highlight added after a texture with black
  texels, or modulated under GL_SINGLE_COLOR), no secondary colour
  without lighting, both faces' secondary colours and a back face's term
  alone, fog after the clamped sum, GL_FLAT's provoking vertex for both
  colours, the raster colour and feedback's primary colours; 111 checks
  at 1.2, 333 with forced FSAA, 0 failures (card B, 2026-11-22).
- `core13` (GL 1.3): `names` (the 34 core multitexture entries: the
  selectors and their queries, every `glMultiTexCoord` form on both
  units, two units drawn and from a list), `transpose` (the three
  matrices by the f and d forms, the `GL_TRANSPOSE_*` queries, a list,
  feedback through the CPU pipeline), `multisample-state` (the enables,
  `glSampleCoverage`'s clamp and invert, `GL_MULTISAMPLE_BIT`, a list,
  pictures unchanged while `GL_SAMPLE_BUFFERS` is 0), `compressed` (the
  format count, the hint, the six generic formats sampled as their base
  formats, 1D, 3D, copy, proxy, list, the errors, S3TC's numbers refused
  with no format listed), `cube-proxy` (recorded, zeroed beyond the size
  and when not square, executed in a list), `version` (GL 1.3 appendix
  F: `GL_VERSION`'s form, then every addition over 1.2.1 by its core
  names with no extension name looked up: the 46 entries, multitexture,
  cube maps, compressed textures, multisample, `GL_ADD`, `GL_COMBINE`
  with table 6.17's sixteen initial values and every function, source
  and operand, `GL_TEXTURE0` as a combine source refused (GL 1.4's
  crossbar), `GL_CLAMP_TO_BORDER`, the transposes).
- `s3tc` (while S3TC is taken: a 4x4 RGB DXT1 image by
  `glCompressedTexImage2D`; `arb-names` while the seven ARB entries are
  given): the raw path `formats`, `rgb-rgba`, `levels`, `nonsquare`,
  `subimage`, `getcompressed`, `getteximage`, `texlevel`, `cube`,
  `proxy`, `errors`, `filter` (across block edges), `border` (also under
  `GlClampSpec`), `list`, `mixed`, `big`, `arb-names`, on hand-made
  blocks (four- and three-colour, index 3, one colour, DXT3's steps,
  DXT5's two modes, random bytes) decoded for the model by
  `gl/tests/dxtref.c` (the card's decode while `gls.dxt_card`, judged
  exactly under GL_REPLACE; the appendix's within 2 in gl-ref); the
  encoding scenes `encode`, `encode-levels` (chains to 1 x 1 given level
  by level, linear filtering within the last levels' partial blocks),
  `encode-sub`, `copytex`, `generic`, `s3-names`, `replaced`, judged by
  the plan's bounds on the blocks read back and drawn.
- GL 1.4's groups, each by its core entries while 1.4 is in force or by
  its extension's names (else "not offered"): `blend14` (`color`,
  `minmax`, `subtract`, `revsubtract`, `separate`, `square`, `state`,
  `attrib`, `list`, `errors`), `swrap` (`incr`, `decr`, `masks`,
  `volume`, `state`), `wpos` (`xyz`, `colors`, `texcoords`, `distance`,
  `bitmap`, `drawpixels`, `select`, `list`), `mdraw` (`arrays`,
  `elements`, `zero-counts`, `locked`, `list`, `errors`), `tex14`
  (`mirror` across the seams, also under `GlClampSpec`; `crossbar`, each
  unit reading another's texture, a unit that is off as (0, 0, 0, 1);
  `lodbias-object`; `errors`), `point14` (`atten`, `rounding`, `clamp`,
  `default`, `smooth`, `polygon-mode`, `msaa`, `state`, `attrib`,
  `list`, `errors`: each point at a window position and eye distance of
  its own, judged against 3.3's derived size in doubles), `scolor`
  (`sum`, `array`, `lit`, `textured`, `fog-order`, `flat`, `rasterpos`,
  `bitmap`, `immediate`, `interleaved`, `list`, `attrib`, `state`; Unreal
  Tournament's 8-byte and Deus Ex's 36-byte records among the arrays),
  `fogcoord` (`coord`, `negative`, `array`, `source`, `rasterpos`,
  `bitmap`, `fog-distance-mode`, `list`, `attrib`, `state`), `genmip`
  (`state`, `2d`, `1d`, `3d`, `cube`, `subimage`, `copy`, `base-level`,
  `npot-chain`, `s3tc`, `footprint`, `depth`, `proxy`, `flag-off`,
  `attrib`, `list`: every level against the box mean of the level
  before, within one step; `footprint`'s base levels of 16384 texels or
  more, which gl/ makes again over a sub-image's footprint only: 339
  checks in the group, 0 failures, card B, 2026-11-30), `depthtex` (`state`, `sample`, `upload`, `copy`, `copysub`,
  `1d`, `mipmap`, `level`, `proxy`, `getteximage`, `errors`, `attrib`,
  `list`) and `shadow` (`state`, `compare`, `linear`, `projected`,
  `clamp-r`, `border`, `non-depth`, `unit1`, `fsaa`, `sgix`), judged
  texel by texel through the compare itself; `tex4` (`units`, `env`,
  `combine`, `texgen`, `texmat`, `arrays`, `immediate`, `targets`,
  `attrib`, `list`, `state`, `feedback`: while `GL_MAX_TEXTURE_UNITS` is
  4 or more); `core14/version` (appendix G by core names with no
  extension name looked up, the state put back by the attribute stacks)
  and `core14/get-all` (gettab's 23 rows of 1.4). The hardware facts the
  groups measure are in `docs/hw/3d.md` and `docs/hw/2d.md`.
- `tex13` (GL 1.3, or the `ARB` rows): `dot3-rgb` (four argument pairs
  under the six alpha functions), `dot3-rgba` (the alpha function
  ignored), `dot3-scale` (both functions at every pair of scales),
  `dot3-unit1`, `dot3-errors`; `border-2d` (s, t, both, NEAREST and
  LINEAR on the six base formats), `border-colours` (four colours on the
  six formats, what each reads back printed), `border-mip`, `border-3d`,
  `border-1d`, `border-cube` (six faces, `GL_CLAMP_TO_BORDER` on s and t,
  the edge otherwise), `border-clampspec` (`GL_CLAMP` under `GlClampSpec`
  and without; gl-gpu runs it in its `GlClampSpec` configuration),
  `border-state`. The hardware facts are `docs/hw/3d.md` "Border
  colour".
- `tex3d` (GL 1.2, or `GL_EXT_texture3D`'s entries): `slices`, `linear-r`,
  `mipmap`, `wrap-r`, `subimage`, `copysub`, `getteximage`, `texlevel`,
  `proxy`, `incomplete`, `enable-order` (cube map, 3D, 2D, 1D),
  `texgen-r`, `texmatrix`, `projected`, `unit1`, `formats`, `border`
  (X2), `attrib`, `list`, `errors`, `max-size`, `ext`, against a 3D
  texture model (nearest with undecided boundaries not judged; the 2D
  model's 8-bit weights, then r's).
- `tex1d`: `basic`, `mipmap` (the level by lambda with t constant),
  `enable` (`GL_TEXTURE_2D` wins), `subimage`, `errors`; `copytex`:
  `image` (into level 0 and levels 1-4), `sub` (clipped by the drawable;
  the 1D forms), `formats` (every base internal format), `paths` (the
  blit and the read-back give the same texels), `fsaa` (the resolved
  colours), `expand` (every 5- and 6-bit value from B5G6R5: the rule the
  2D engine follows printed); `getteximage`: `formats`, `types`,
  `levels`; `texlevel/params`; `proxy/levels`; `texborder/e4`;
  `texindex/maps` (colour-index bytes and bitmaps through the shift,
  offset and I_TO_x maps).
- `attrib`: one scene a group (`current`, `point`, `line`, `polygon`,
  `polygon-stipple`, `pixel-mode`, `lighting`, `fog`, `depth-buffer`,
  `accum-buffer`, `stencil-buffer`, `viewport`, `transform`, `enable`,
  `color-buffer`, `hint`, `eval`, `list`, `texture`, `scissor`: set,
  push, change, pop, then `glGet` and a picture compared), `all`,
  `depth` (16 deep, the 17th push overflowing), `client`.
- `pixstore`: `unpack` (glDrawPixels under row lengths, skips, every
  alignment and swapped bytes), `swap`, `pack` (glReadPixels under the
  pack state, the bytes between the groups untouched), `bitmap`
  (GL_BITMAP's bit order, row length in bits, skip pixels), `images`
  (GL 1.2's four image fields as state: the glGet forms, the client
  stack, not compiled into lists, ignored by 2D images).
- `packed` (GL 1.2): `teximage`, `drawpix`, `read`, `getteximage` (every
  packed type in each format of table 3.8 through each image command),
  `swap` (swapped elements both ways), `pairing` (the errors, nothing
  written), `list` (a list's packed images).
- `rpos`: `transform` (every form of glRasterPos through the matrices,
  viewport and depth range, the current colour, coordinates and
  distance), `clip` (outside the view volume or a clip plane invalid, on
  the boundary valid), `lit` (the lit colour), `texgen` (generated and
  transformed coordinates).
- `bitmap`: `glyph`, `move` (the position moves, also off the window),
  `invalid` (an invalid position draws nothing with any of the three
  commands), `scissor` (the scissor, the depth test at the raster depth,
  blending), `textured` (at the raster texture coordinates), `fog` (at
  the raster distance).
- `drawpix`: `formats` (every colour format in every type), `zoom`
  (whole, mirrored and fractional factors), `transfer`, `maps`
  (`GL_MAX_PIXEL_MAP_TABLE`), `index`, `index-transfer`, `blend`,
  `depth-test`, `clip`; `copypix`: `color` (zoomed, mirrored, onto
  itself), `transfer`, `clip`; `zsrect`: `depth` (depths under the depth
  test, mask and scissor), `stencil` (indices under the write mask and
  scissor; bytes, bitmaps, shift, offset, map), `transfer`, `copy`
  (glCopyPixels of depth and stencil).
- `tex`: `formats` (24 internal and client format pairs), `env` (the four
  GL 1.1 modes on six base formats), `filter`, `mipmap` (every
  minification filter at levels of detail -1 to 7.25), `wrap` (REPEAT and
  CLAMP with GL_CLAMP's edges under LINEAR), `subimage`, `names`,
  `incomplete`, `respec`, `max-size` (4096 x 4096), `stream` (a texture
  rewritten by glTexSubImage2D before each of 192 quads of one frame,
  whole at 8 x 8 and by its first rows at 128 x 128, as Unreal Tournament
  and Quake 2 stream their lightmaps); the model samples by GL 1.1 3.8
  with the card's 1/256 filter weights.
- `swap`: `interval` (WGL_EXT_swap_control's name, functions and
  interval).
- `arrays`: the six polygon primitives from arrays by `glDrawArrays`, by
  byte, short and int indices, by `glArrayElement` and by
  `glDrawRangeElements`; 24 vertex and colour formats; six interleaved
  formats; arrays that are off; coordinate arrays.
- `cva`: two passes unlocked and locked, Quake III's colours enabled
  after the lock, a repointed locked array, indices past the lock,
  errors, `respecify` (colours locked with the positions, drawn,
  rewritten in the same memory and specified again with glColorPointer at
  the same address, drawn again: the Quake III engine's fog pass).
- `mtex` (`GL_MAX_TEXTURE_UNITS_ARB`, 4 x 4 modes on two units, unit 1
  alone, each unit's coordinate array, per-unit state), `envadd`,
  `clip` (six planes, planes under rotations, a plane through depth),
  `stencil` (Quake III's shadow volumes, clears, masks), `bgra` (texels
  and read-back).
- `tex4` (four texture units, `docs/history/plans/gl14-plan.md` WP9; units 2 and
  3's scenes run while `GL_MAX_TEXTURE_UNITS` is 4 or more, else "not
  offered"): `units` (the count, each unit's selectors, `GL_TEXTURE0` +
  the count refused; `caps.c`'s pending row of 4 names it), `env` (GL
  1.1's environments and `GL_ADD` on three and four units, a unit off
  between, two sets of base formats), `combine` (`GL_COMBINE` on units 2
  and 3; the crossbar's `GL_TEXTURE0` .. `GL_TEXTURE3` while given),
  `texgen` (object and eye planes on all four, a generated q on unit 3),
  `texmat` (units 2 and 3's matrices, a projective one, unit 2's stack),
  `arrays` (a coordinate array each of 2, 3 and 4 components, indexed,
  element by element, locked, one off, interleaved on unit 3),
  `immediate` (four units with lighting, a q on unit 1 from a vertex on,
  unit numbers as targets, `glRect`, GL 1.4's colour sum and fog
  coordinate beside them), `targets` (1D, cube and 3D textures on units 1
  to 3), `attrib`, `list`, `state` (every unit's queries and raster
  coordinates), `feedback` (unit 0's coordinates only, 5.3).
- `lists`: `undefined` (`glCallList`, `glCallLists`, `glIsList`,
  `glDeleteLists` of lists that are not defined, inside `glBegin`/`glEnd`
  too, errors), `compile` (nothing executed under `GL_COMPILE`),
  `compile-execute`, `nested` (lists calling lists), `nesting` (64 deep,
  the 65th call ignored, `GL_MAX_LIST_NESTING`), `calllists` (the ten
  name types with `glListBase`, table 5.2), `state` (enables, scissor,
  colour mask, a clip plane set by lists), `texture` (`glTexImage2D` and
  `glTexSubImage2D` keep their image as compiled), `arrays`
  (`glDrawArrays`, `glDrawElements`, `glArrayElement` compiled by
  element), `redefine`, `delete` (and `glGenLists`' names), `in-begin`
  (`glCallList(s)` between `glBegin` and `glEnd`), `errors` (the list
  commands' errors and the commands given while compiling); 148 checks
  on Mesa per configuration (2026-11-21). `compat/unit-numbers` (not GL: Quake III's
  `r_primitives 3` strip with unit numbers 0 and 1 as
  `glMultiTexCoord2fARB` targets draws as with the enums; 2 stays
  GL_INVALID_ENUM).
- `fog`: `modes` (the three modes at six eye depths under a glOrtho whose
  clip z is neither |z_eye| nor w), `depth` (the linear factor's clamps
  and EXP2 along the depth, per pixel), `across` (GL_EXP across the eye
  plane, |z| of each pixel), `floor` (a floor under a frustum, GL_LINEAR
  and GL_EXP), `units` (fog after GL_MODULATE on unit 0 and GL_ADD on
  unit 1), `alpha`, `state`.
- `fogdist` (GL_NV_fog_distance): `state`, `radial` (EYE_RADIAL_NV and
  EYE_PLANE_ABSOLUTE_NV on a plane at z -10 drawn in quads of 4 x 4
  pixels), `plane` (GL_EYE_PLANE's signed z in front of the eye and
  across the eye plane).
- `aniso` (GL_EXT_texture_filter_anisotropic): `max` (caps.c's limit),
  `state`, `levels` (the level a 16:1, 4:1 and 4:4 footprint samples at
  anisotropy 1, 2, 4 and the largest, on a texture whose seven levels are
  one colour each), `forced` (the driver's forced level, judged only in
  the run that forces it).
- `combine` (GL_EXT/ARB_texture_env_combine): `functions` (the six
  functions at every pair of colour and alpha scales on one unit),
  `sources` (the four sources through the four colour and two alpha
  operands as REPLACE's Arg0, INTERPOLATE's Arg2 and ADD_SIGNED's Arg1 on
  unit 1), `units` (four two-unit environments, Unreal Tournament's and
  Serious Sam's modulate at twice among them, on six base format pairs),
  `fog`, `state`; each picture also blended by its alpha, so that alpha
  shows at 16 bpp.
- `combine4` (GL_NV_texture_env_combine4): `add` (GL_ADD and
  GL_ADD_SIGNED of four arguments with GL_ZERO and the other unit's
  texture as sources: Unreal Tournament's fog-map environment), `state`.
- `lodbias` (GL_EXT_texture_lod_bias): `max`, `levels` (the level a 2:1
  and a 4:1 footprint samples under ten biases), `units`, `state`.
- `texlod` (GL_SGIS_texture_lod): `max-level`, `base-level`, `clamp`,
  `state`; `edge` (`clamp`: GL_CLAMP_TO_EDGE on s, t and both, NEAREST
  and LINEAR).
- `light`: `directional`, `point` (attenuation, per vertex), `spot`
  (cutoffs 30 and 60, exponents 4 and 0, the triangles at the cones'
  edges not judged), `specular` (the half vector under the infinite and
  the local viewer, shininess 16), `normalize` (GL_NORMALIZE off and on
  under a scaling modelview, N.L above 1), `eight` (eight lights and
  GL_MAX_LIGHTS), `arrays` (normals as floats and bytes through
  glDrawElements with the colour material), `position` (lights given
  under a modelview stay in eye coordinates), `rescale`
  (`GL_EXT_rescale_normal`: four unit normals under a uniform scale of 2
  and under a scale of (2, 0.5, 0.5)), `two-side` (both windings,
  glFrontFace(GL_CW), one-sided again), `two-side-material` (the colour
  material by face and mode, a specular term on one face alone, the
  local viewer), `two-side-cull`, `two-side-flat` (the provoking vertex's
  colour of the face shown), `two-side-lines` (GL_LINES and GL_LINE
  outlines), `specular-overflow` (an unnormalised normal with a high
  shininess on a face turned from the light: the ambient term).
- `material`: `colour` (GL_COLOR_MATERIAL's five modes), `emission`,
  `shininess` (0, 1, 8, 128), `alpha`, `track`.
- `texgen` (`object`, `eye`, `q`, `mixed`, `sphere`, `normalize`:
  GL_SPHERE_MAP of scaled normals with GL_NORMALIZE and lighting off) and
  `texmat`
  (`affine`, `projective`, `q`, `stack`, `arrays`).
- `cube` (GL_ARB_texture_cube_map): `faces` (24 directions, each texel of
  each face), `normal`, `reflection`, `precedence` (before
  GL_TEXTURE_2D), `incomplete` and `incomplete-2d` (an incomplete cube
  map: the unit off), `max-size` (a 2048 cube map's corners and middles),
  `wrap-r` (`GL_TEXTURE_WRAP_R` set, answered, a non-wrap value refused,
  the picture unchanged), `mip-levels` (a mipmapped cube map: a level
  by the footprint on each face, `GL_TEXTURE_BASE_LEVEL` and
  `GL_TEXTURE_MAX_LEVEL`).
- `msaa` (GL 1.3 3.2.1, 3.3.2, 3.4.4, 3.5.6, 4.1.3, 4.2.3): `buffers`,
  `enable`, `toggle`, `coverage`, `coverage-invert`, `coverage-off`,
  `alpha-coverage`, `alpha-one`, `alpha-off`, `smooth`, `points`,
  `lines`, `clear`, `read`, `copypix`, `copytex`, `drawpix`, `attrib`,
  `list`, `wins`, each judged by what GL says for the drawable: sample
  buffers GL sees (`gls.app_ms`: `GL_MULTISAMPLE` decides and 4.1.3
  applies), the tab's forced FSAA (by samples, no 4.1.3) or one sample;
  the per-sample models at `gls.pos`, the coverage by the lowest-samples
  rule, alpha to coverage by region means (none at 0, all at 1,
  monotone, within 1/N). Not judged: `glDrawPixels` under a fractional
  zoom and the point's circle (`gl/design.md` 12).
- `fsaa`: `edges` (a flat triangle on the 1/16 grid and a rectangle on
  pixel edges against `nv50_ms_tri_cover`, the Direct3D scenes' model:
  every pixel the samples cover in part must be blended under a forced
  level and none at 1x), `blend` (the same at alpha 1/2), `depth` (a
  quad's edge through column 20 and a sloped plane read as floats: the
  mean of the samples, the plane's depth at the centre within 1e-5),
  `stencil` (the centremost sample's index across the edge).
- `eval`: `map1`, `map2` (curves and patches of every target),
  `mesh1`, `mesh2` (the three modes), `normals` (`GL_AUTO_NORMAL` and the
  normal map), `texcoords`, `getmap`, `getmap-order`, `order-max`
  (`GL_MAX_EVAL_ORDER`).
- `basic/get-all`: `gl/tests/gettab.h` through the GL API (the count,
  the four queries agreeing, `glIsEnabled`, GL's initial value except
  for the state the scenes cannot put back).
- `index` (colour index in an RGBA context, `gl/design.md` 12): `state`
  (the calls, their `glGet` values and errors), `draw` (the picture
  unchanged by them, the index array enabled); `accum` (no accumulation
  buffer): `none` (`glAccum`'s errors, `glClearAccum`'s value kept
  and clamped), `clear` (`glClear` with `GL_ACCUM_BUFFER_BIT` clears the colour
  buffer and nothing else, without an error).

The light models are GL 1.1 2.13.1 per vertex in doubles, the triangles
interpolated; the texture models sample a 4 x 4 texture or a cube of 24
colours under GL_REPLACE, not judging pixels within 0.05 texel of a
texel's edge.

**Output.** Lines are `gl-gpu: ok   <scene> <what> (<config>): ...`,
`gl-gpu: FAIL ...` with the first three wrong pixels (`x,y=got/want`
RGBA) and a map of the lowest rows, `gl-gpu: info ...`, gl/'s own `gl:
...` log; the last line `gl-gpu: done: N failure(s) of M checks`. On
record (reference setup, card B): the whole run 29110 checks, 0
failures (`make hw-test`, 2026-11-23); one forced FSAA level of every group
takes about 6 s and 652 checks (2026-11-16).

### 2.7 gl-ref

`build/gl-ref [group|group/name ...]` (`make gl-ref-check`; not in `make
test`) runs the same scenes on the host's own OpenGL, Mesa's llvmpipe,
offscreen: libEGL opened at run time (no headers), the surfaceless
platform, RGBA8 D24S8 pbuffers of 64x48 and 67x53, the compatibility
profile, `LIBGL_ALWAYS_SOFTWARE` (the host's GPU is not used, the card
never). It checks the scenes' models against an independent GL: a scene
that fails here and passes on the card has a model that follows the card
or a case GL leaves open; one that fails on the card and passes here
points at gl/. Mesa takes `GL_CLAMP` to the letter (the run uses
`clamp_spec`). Two further configurations, "64x48 rgba8 d24s8 llvmpipe
msaa 4x" and "8x", bind a framebuffer object of that many samples for
the scenes (`gls.app_ms` 1, `gls.pos` from `glGetMultisamplefv`: Mesa's
positions, the card's numbers mirrored at 8x, so the per-sample models
are checked at other positions than the card's); gl-ref's
`glReadPixels`, `glCopyPixels` and `glCopyTex*` resolve the object by
`glBlitFramebuffer` and read there, and its `known_ms[]` holds what
differs only there: depth through the blit as one sample (`read/depth`,
`fsaa/depth`; gl/ reads the mean), `glDrawPixels` under a fractional
zoom, Mesa's `glDrawPixels` writing every sample under
`glSampleCoverage` (GL 1.3 4.1.3 applies to pixel rectangles too), and
llvmpipe's aliased smooth points and polygons in the `msaa` group. Checks about gl/ or the G92 rather than GL (gl/'s limits
and strings, its 8-bit storage of RGBA4/RGB5_A1/RGB5, its completeness
rule, the card's 1/256 filter weights, GL 2.0's sizes that are not powers
of two) print `gl-ref: known ...` with the reason and are not counted.
Without libEGL it prints `gl-ref: skipped`. On record (reference host,
Mesa 26.0.8, 2026-11-23): 7036 checks, 0 failures, 352 known; with GL
1.4's groups and four texture units 9246 checks, 0 failures, 536 known
(2026-11-27).

Known differences on Mesa 26.0, each with its reason:

- `fog/across`: Mesa 26.0 takes |z_eye| per vertex and interpolates it
  (ref/mesa's 27.0-devel takes it per fragment, as gl/ does).
- `aniso/forced` judges nothing there (Mesa forces nothing); llvmpipe has
  both fog and anisotropy extensions, anisotropy up to 16.
- `basic/fresh`'s depth: Mesa's new pbuffer reads depth 0; GL leaves it
  undefined.
- `compat/unit-numbers`' target `GL_MAX_TEXTURE_UNITS`: Mesa masks the
  target and has eight units.
- `basic/get-all` accepts two of Mesa's answers and prints them as
  notes: `glGetIntegerv` of a matrix converts its entries like colours
  (Mesa's `get.c` `TYPE_MATRIX`, `FLOAT_TO_INT`; GL 1.1 6.1.2 rounds
  them), and on the pbuffer `GL_DRAW_BUFFER` is `GL_BACK` while
  `GL_DOUBLEBUFFER` is false.
- `eval/getmap-order`: Mesa returns a 2D map's `GL_COEFF` v fastest,
  gl/ u fastest as the reference page says.
- `eval`'s automatic normal over a reversed domain: Mesa 26.0 does not
  turn it over (ref/mesa's 27.0-devel does; inferred from the picture).
- `select/polymode`: Mesa selects what the polygon mode would draw (a
  polygon around the volume drawn as points or lines is no hit; GL 1.1
  5.2: the polygon itself). `feedback/reset`: Mesa 26.0 writes
  GL_LINE_TOKEN for every segment of lines, strips and loops.
  `feedback/flat`, `feedback/flat-lines`: llvmpipe returns each vertex's
  own colour under GL_FLAT. `feedback/edgeflag`: Mesa 26.0 writes nothing
  for a primitive with an edge flag under GL_LINE and GL_POINT and leaves
  out the edge the clipping adds.
- `xform/vertex-w`'s lit part: Mesa's lights take the eye coordinates
  undivided by w (`ffvertex_prog.c`).
- The rasterisation groups: Mesa reports its own line width and point
  size ranges; its edge flags on strips differ; llvmpipe follows none of
  the card's line-stipple counter rules and draws smooth points and
  polygons aliased.
- `s3tc`: Mesa takes S3TC in `glCompressedTexImage3D` and 3D textures
  (its OpenGL ES 3 compatibility), refuses it in 1D textures and with a
  border (gl/ stores the base format), applies the block rule to a
  sub-image at (0, 0) too, stores `GL_COMPRESSED_LUMINANCE` and
  `_LUMINANCE_ALPHA` compressed, and answers a compressed level's
  internal format with the EXT format for an S3 name; the model decodes
  by the appendix's arithmetic there.
- `packed`: Mesa widens 5- and 6-bit fields by bit replication in
  glDrawPixels and 10-bit ones in glGetTexImage (GL 1.2.1: to the
  nearest).
- `tex13/border-cube`: llvmpipe clamps a cube map's s and t to the edge
  whatever the wrap.
- `core13`, `tex4/units`: Mesa's `glActiveTexture` accepts units beyond
  its coordinate units (beyond 32 too), it takes
  `GL_SAMPLE_COVERAGE_INVERT` as an enable, and it compiles a cube-map
  proxy into a list (5.4 executes it).
- `spec/fog`: Mesa does not clamp the colour sum before fog.
- `tex3d`: Mesa strips borders (`border`, `texlevel`), answers
  `GL_RGBA` for an undefined level's internal format, takes the next
  complete target (`incomplete`), accepts sizes that are no powers of two
  and refuses `GL_DEPTH_COMPONENT` with `GL_INVALID_OPERATION`
  (`errors`): later versions' rules.
- `texborder/e4`: Mesa strips a texture border (sizes without it,
  border 0, offset -1 refused).
- `attrib/enable`: Mesa's `pop_enable_group` does not restore the light
  enables (GL 1.1 table 6.10 lists them under lighting/enable);
  `attrib/color-buffer` after `glDrawBuffer(GL_NONE)` and back: on the
  pbuffer Mesa's draws reach no buffer `glReadPixels` reads.
- The pixel groups: Mesa reads swapped bytes wrongly together with
  skips; it does not fog bitmaps, and a bitmap takes the current instead
  of the raster texture coordinates; `glDrawPixels` leaves out the index
  shift and offset and the stencil map; maps of different sizes map
  wrongly; `GL_LUMINANCE_ALPHA` reads 0 in the 32-bit integer types.
  `GL_STENCIL_INDEX` and `GL_BITMAP` make Mesa print without end, so
  those parts are skipped on it.
- `cube/incomplete-2d`: Mesa takes the next enabled target with a
  complete texture (`texstate.c` `update_ff_texture_state`), gl/ the
  cube map, the first enabled one, which leaves the unit off when it is
  incomplete.

Every `light`/`material` scene that reads the viewer, the diffuse clamp
or the spot exponent fails on Mesa when the model takes Direct3D's rules
instead (checked once by hand).

## 3. Guest test programs

Built by `make win98` into `build/win98/<tool>/`, packaged into
`install/out/bench/`. Sources and header comments in `tools/win98/`.

### 3.1 Output conventions

- Every line goes where the driver logs (`tools/win98/common/tlog.h`,
  `tlog16.h`): on first use the tool asks nv50core.vxd with an empty
  LOG_WRITE which targets to use; in the VM that is port 0xE9, i.e.
  `$DEBUGCON` on the host; on a PC the VxD's log ring, read with `nvlog`.
  Without the VxD (or an older one): port 0xE9. Lines keep their prefix,
  so `grep '^ddtest:' "$DEBUGCON"` works.
- A check line is `<tool>: ok   <what>` or `<tool>: FAIL <what>`; d3dtest
  also prints `SKIP <what>: <why>` (counted apart); d3d8test prints
  `FAIL(known: <why>)` for scenes known to fail, counted apart from the
  failures.
- The last line counts: `d3dtest: done: 0 failure(s)`, `ddtest: done, 0
  failure(s)`, `d3d8test: done: 0 failure(s), 0 known failure(s)`,
  `gammatest: done: 0 failure(s), 0 skip(s)`, `haltest: done: 0
  failure(s)` (its children print `haltest: ROLE PID: ...` and end with
  `end:`), `sehtest: done: 0 failure(s)`, `gltest: done: N failure(s)
  of M checks`. **0 failures is the pass.**
- Subcommands are matched against the end of the command line (`ddtest
  vsync`, `d3dtest fog`, ...); nothing else on the line matters.
- The Direct3D and DirectDraw tests write nothing to disk.

### 3.2 The programs

The last column is the latest result on record (reference setup; the VM
unless said otherwise).

| Program | What it checks | Arguments | Latest result on record |
| --- | --- | --- | --- |
| `ddtest` | nv50hal.dll's DirectDraw HAL: the primary (caps, Lock, GDI readback), video-memory surfaces (8/16/32 bpp, a 64-surface leak check, a 16 MB surface), every Blt case on the HAL against DirectDraw's emulation byte for byte (fills, overlapping copies, clip lists, source colour keys, stretches, system-to-video copies), flip chains (the display start read from the VxD after every flip, flip rate with DDFLIP_WAIT, vertical-blank waits, GetScanLine), exclusive modes 640x480x8/16/32, reclaim of a killed child's surfaces, flip rates under every vsync / frame-limit setting (a frame limit by time never exceeded and met within a tenth, since a guest on a loaded host misses slots: 112 of 120 a second at a host load of 4 to 5, 2026-11-27) | none: everything; `desktop`: the primary and surface checks in the current mode; `gdi16`: GDI's 16-bit readback calibration; `vsync`; `reclaim`; `exclkill`: a child in exclusive mode at 640x480x16 with its flip chain's second buffer on display ended by a plain TerminateProcess, the display's start for 5 s after it, the mode, then a second start with every HRESULT logged, the desktop's mode put back at the end (checks: the mechanics, the desktop's base on display within 5 s of the kill, the mode at the end; the rest information, `docs/ddi/runtime.md` 2); `flipat W H [BPP [BACKS [HOLD]]]`: the flip checks in one exclusive mode with 1-5 back buffers (BPP 32, BACKS 1 by default), each back buffer's GPU fill read back through BAR1 and the display starts checked against the chain's layout (base + k x frame), a chain DirectDraw emulates in system memory (the HAL refused it) said "emulated" with those checks skipped; HOLD seconds: then the chain's last buffer on the screen, top half red (GPU fill), bottom half green (CPU write), between `flipat: HOLD` lines; diagnostics: `rate`, `latch`/`latch2`/`latch3`, `band`, `look8`/`look16`/`look32`/`vlook8`, `pal`, `ddex1`, `flip3`, `fliptrace` | 273 lines, 0 failures (2026-11-18); 171 checks at the DirectDraw gate |
| `d3dtest` | the DX7 Direct3D HAL: targets and clears, pre-transformed scenes against DX7's RGB software device (coverage exact, colours within tolerance; the fill rule exact), textures (every format, filtering, address modes, mip selection, DXT1-5 with NVIDIA's DXT1 decode, TEXBLT), bump mapping, colour keying, table fog, ZBIAS, transform and lighting against the runtime's software T&L, legacy DX5/DX6 interfaces, dither, anisotropy, forced FSAA | none: everything; `aniso`, `bump`, `ckey`, `fog`, `fsaa` (with transparency antialiasing's ladder at 4x, and 4x once more at 16 bpp), `legacy` (with dither), `dither`; `fs16` (a probe); `entries`: GetInfo, SetRenderTarget and the clears of the DX7, DX6, DX5 and DX3 interfaces, each clear read back; `exitlive`: a DX7 device left alive at ExitProcess (DDHELP's ContextDestroyAll) | 299 lines, 0 failures; `legacy` 111 lines, 0 failures (2026-11-18; the same with transparency antialiasing built in, 2026-12-01); `fsaa` 37 lines, 0 failures (2026-12-01; the same with the sharpened alpha the default, 2026-12-02); `entries` 8 checks, `exitlive` 2 (2026-11-17); 125 checks at the Direct3D gate |
| `d3d8test` | the DX8 path: caps and formats as an application sees them, user-memory / vertex-buffer / indexed draws, vertex declarations over streams, state blocks, blend ops, the colour write mask, DX8 filters, vs 1.1 and ps 1.1-1.4 scenes (shaders assembled at build time), a Clear in each half's viewport after drawing in the other half, user clip planes behind a vs (clip space), fog after a shader, anisotropy, FSAA (forced and explicit, MULTISAMPLEMASK, rectangles over the screen's top row and left column at the full colour), ZBIAS, limits (4096x4096 textures, MaxTextureRepeat), point sprites, Present rates, a full-screen device's exit (its last unpresented draws must not land on the repainted desktop) | none: everything; `fsaa`, `aniso`, `limits`, `present`, `exit`; `taa`: transparency antialiasing with the driver's switch on (forced 2x (not taken), 4x, 8x and 1x on X8R8G8B8 and R5G6B5, explicit 4x with MULTISAMPLEMASK; the ladder, a point-sampled texture's every alpha, a bilinear cutout, the Serious Engine's layers, the cases left alone, a live switch-off; against `nv50_ms_a2c_mask`, the variant from `TaaVariant`, a sharpened alpha's by `nv50_taa_sharp_alpha8` with the texture's fwidth from its quads; the settings put back); `draw`: everything but Present's rates, the forced anisotropy (both change the driver's settings) and the full-screen exit, for a run beside another 3D program (3.3) | 355 lines, 0 failures (the reference VM, card B, 2026-12-03); `draw` 280 checks, 0 failures (the reference VM, card B, 2026-12-01); `exit` 4 lines; `present` 21 lines, every interval measured; `fsaa` 174 lines (132 checks), 0 failures (the reference VM, card B, 2026-12-03); `taa` 76 checks, 0 failures (the reference VM, card B, 2026-12-01; the same with the sharpened alpha the default and with TaaVariant 2, 2026-12-02, and with the scenes at the screen's corner, 2026-12-03); 195 checks at the DX8 gate |
| `gammatest` | the gamma ramp through GDI, IDirectDrawGammaControl and IDirect3DDevice8, each read back through the API and through the VxD (GAMMA_GET, GAMMA_LUT), held 3 s with a `HOLD` line for the capture device. Then the ramp around a program's own changes with a `HOLD` after each (the order of the runtime's requests is in the VxD's `gamma:` lines), and the gamma rule (`core/disp/design.md` 10) | none: all; `gdi`, `ddraw`, `d3d8`, `ddmode` (a flip chain and an offscreen surface, SetDisplayMode to 800x600x32 and 640x480x16: the screen's ramp is the new primary's), `d3dreset` (Reset to the same 640x480 and to 800x600: the ramp on after each), `d3drelease` (a device at the desktop's mode released with the ramp on: the identity), `gdimode` (an OpenGL context current, a ramp through GDI, ChangeDisplaySettings to 800x600 and back: the ramp kept, then the context deleted: the identity), `gdiloader` (a child without video memory sets a ramp and exits: it stays until the next mode change), `gdiexit` (a child with an OpenGL context sets a ramp and exits: the identity), `crash` (a child killed with a ramp set, also with `GammaDeathReset` 0), `hold` (GDI's half ramp for 20 s) | 341 lines, 0 failures, 0 skips, and `crash` with `GammaDeathReset` 0 0 failures (the reference VM, 2026-12-04) |
| `haltest` | the HAL from several processes at once (`hal32/design.md`, the HAL lock): children of itself, all windowed, synchronised by named events; roles `dd` (fill, Blt, Lock and read back every pixel), `tex7` (DX7 mipmapped textures made, locked, released), `d3d8` (a textured quad per new texture, the centre read back), `sb8` (state blocks recorded interleaved with a partner), `kill`, `abandon`, `mix` (d3d8 and dd in one process); afterwards video memory and the VxD's BOs back where they were (the leak check is the parent's, after every child is gone; a child retries DDERR_SURFACEBUSY). Faults injected into each entry point (the structured-exception frame) | `stress [s [roles]]` (default 60 s, dd,tex7,d3d8,d3d8), `sb`, `kill [n]`, `endtask [n]` (n children, default 4, held inside CreateSurfaceEx by LockHoldMs, set 2000 first; each to be ended by the Close Program dialog after the line `END TASK NOW`: Ctrl+Alt+Del, the victim "zz endtask victim", End Task, and End Task again at "not responding", then a dd child after each says whether DirectDraw still serves), `abandon [same]`, `set NAME N` (a DWORD of the HAL's registry key), `role ROLE ...` (one child); `fault ENTRY KIND [AFTER [COUNT [ROLE]]]` (a victim child armed with `SehTest` for its pid beside a bystander, then a dd pass and the leak check; the victim logs every HRESULT that is not S_OK), `fault arm ENTRY KIND [AFTER [COUNT [PID]]]` (the switches only; then any program), `fault all KIND`, `fault disarm` | 2026-11-14: `stress 300` 6.06 million lock acquisitions, 0 waits; `stress` three times and `stress 15 d3d8,tex7` four times 0 failures, 556 000 d3d8 draws; `sb` 20 rounds, `abandon`, `abandon same` 0 failures; `kill 5` (LockHoldMs 2000) four deaths inside CreateSurfaceEx taken over at once, then DDRAW.DLL's clients wedged (the runtime's, docs/ddi/runtime.md sections 5 and 10). `fault` for entries 5, 8, 9, 10, 15 (d3d8 and tex7), 18, 19 and 25 (kinds 1, 3-7) 0 failures each, one FAULT line per fault, the lock given back; `fault 25 1 0 100` the context dead after 16 |
| `sehtest` | the HAL's structured-exception frame (`hal32/seh.h`) in an ordinary process: kinds 1-5 caught and answered (read and write of 0x10, a call of 0xFF0, integer division by zero, `ud2`); EBX/ESI/EDI/EBP/ESP and fs:[0] after a fault as before; 100 000 faults in a loop (the time per fault); a second thread; a guard inside a guard; KERNEL32's own frames (`IsBadReadPtr`, `lstrlenA`); the unwind of a frame below ours and through ours from a frame above; the x87 state after a fault; a fault inside the log, answer and resume stages; the first bytes of KERNEL32's RtlUnwind | none: RtlUnwind and a jump (the HAL's way); `ctx`: the changed CONTEXT | both variants 0 failures: a fault 1.5 us (jump) / 1.0 us (context), a guarded call without one 6.7 ns; the access-violation record's two parameters are 0 and ffffffff whatever the access (2026-11-14, docs/ddi/runtime.md section 10) |
| `gdibench` | nv50.drv's 2D path through GDI | none: timings with GPU drawing on, off, on; `check`: 27 cases drawn by the GPU and by the DIB engine, compared pixel for pixel (lines `gdicheck:`); `matrix`: the check in every mode of 8 bpp and up, switched live; `soak N`: N minutes of random drawing with the cursor visible, a check every minute, a mode switch every ten; `stats`; `trap`: a PGRAPH trap and its recovery time | `matrix` 15 modes, 0 pixels different; `soak 60` 2.9 million operations, 59 checks, 5 mode switches (2026-11-02) |
| `xmmtest` | SSE state across task switches: CPUID, CR4.OSFXSR, 4 threads each with its own XMM and MXCSR pattern over thousands of switches, an SSE2 integer instruction | none; exit code 0 = all good | ok with `-cpu pentium3,+sse2` (2026-11-09) |
| `inputtest` | what DirectInput 5 and the window messages receive of injected input | `[seconds] [/kbd ex\|nonex\|off] [/mouse ex\|nonex\|off] [/log FILE]` (default 30 s, `C:\INPUTTEST.LOG`) | rcinput.vxd's keys and mouse reach DirectInput, keybd_event's do not (2026-11-13) |
| `dispprobe` | where the display start lives in the VBE modes and how vertical blank looks (registers diffed around VBE 4F07, the line counter, port 3DA) | none; `write`, `enc`, `enc8`, `enc16`, `show`. The screen jumps by 64 and 128 lines for a moment | answered for the VM's VBIOS (2026-11-02); in the kit for a PC's |
| `gldemo` | a visible GL program for the swap, modes, swap interval and gamma; checks four marks of its own picture on the screen once a second | `[WxH] [full[=WxHxBPP]] [interval=N] [gamma=G] [secs=N] [front] [at=X,Y] [always] [nap=N] [modes[=SECS]] [cycle=N] [ms=N]` (`ms=N`: the window's format through `wglChoosePixelFormatARB` with N samples, the pointer taken under a dummy window's deleted context; the format, `GL_SAMPLE_BUFFERS` and `GL_SAMPLES` logged) | lines `gldemo: ok`/`FAIL`/`info`, `gldemo: done: N failure(s)`; through `tools/vm/glrun.sh gldemo ...` |
| `gltest` | the OpenGL ICD through the system's `OPENGL32.DLL` and GDI: the scene groups of `gl/tests/scenes*.c` (2.6) that `gl-gpu` runs on the card from Linux, each on three windows (64x48 and 67x53 on pixel format 1, depth 24 with stencil 8; 67x53 on format 3, depth 16; the desktop's colour format), read back with `glReadPixels` and compared with the scenes' own model; extension entries come from `wglGetProcAddress`, which gives only reported ones, so a pending caps row is run on a build that carries it; the aniso and fsaa models take the tab's settings as `SETTINGS_GET` finds them; `basic/fresh` first on each window. `pf`: the formats as GDI lists them (the driver's three first, neither generic flag; the 24 generic ones after), `ChoosePixelFormat`'s picks for the games' requests, a context on each format whose bits are the descriptor's, the raster scenes on format 2, what `wglGetProcAddress` and `wglShareLists` reach; `swap`: four coloured quarters, `SwapBuffers`, the window's pixels on the screen read through GDI (also `swap:NAME`: first, covered, move, resize, front, interval, mode, gamma, dropped); `wgl` (or `wgl:NAME`; the pointers taken under a dummy window's context, deleted before the calls): `strings` (both functions, the string's form, NULL for no DC, with a context, with none, after the last one went, `GL_EXTENSIONS` with `WGL_EXT_swap_control` alone among the WGL names), `attribs` (every attribute of every format against its descriptor, the count also for format 0, the errors by `GetLastError`), `choose` (each answer by the extension's rules and Mesa's order; NeHe 46's, the Serious Engine's and Soldier of Fortune II's requests), `flow` (a format chosen with no context, set on a second window, a frame on the screen), `set` (every format on a fresh window, `GL_SAMPLE_BUFFERS` and `GL_SAMPLES` as its attributes say, also beside the tab's 8x); `share`: `wglShareLists` of a fresh context, each context calling the other's display lists and drawing its textures, a deletion in one seen in the other, a context with texture names or lists of its own refused and given neither; `copy`: `wglCopyContext` of attribute groups; `font`: `wglUseFontBitmapsA` and `wglUseFontOutlinesA` (polygons, lines, extruded) drawn by the ICD and by the system's software renderer ("GDI Generic", format 6) in the same process, compared pixel for pixel (lines on exact pixel edges within a one-pixel neighbourhood: the two rasterisers put them one pixel apart), and Arial's bitmaps against GDI's glyph bitmaps; `getproc`: `wglGetProcAddress` by the version `GL_VERSION` names, every core-named entry of GL 1.2, 1.3 and 1.4 (the 47 of 1.4) given while its version is reported and NULL before; the `ARB` names of 1.3's entries and the 47 `EXT` and `ARB` names of 1.4's given only while their extension is named in `GL_EXTENSIONS`, whatever the version (`glBlendEquationEXT` by `GL_EXT_blend_minmax` or `GL_EXT_blend_subtract`; `glDrawRangeElements` also while `GL_EXT_draw_range_elements` is), the `EXT` 3D entries by `GL_EXT_texture3D`, the imaging subset's other entries NULL without `GL_ARB_imaging` (`glBlendColor` and `glBlendEquation` are 1.4's), a GL 1.1 name NULL or `OPENGL32.DLL`'s own export; `msaa:N` (N 2, 4, 8): the named groups (none: every group) on the three windows of gl-gpu's configurations on the twins of formats 1, 1 and 3 with N samples, each window's sample buffers taken from GL; `dxtspeed` (only when named): the S3TC encoder's speed in the guest, `glTexImage2D` of 256 x 256 images and whole chains into each S3TC format and `GL_RGBA8`, timed to `glFinish`; `texspeed` (only when named): the upload timing of `gl/tests/scenes_texspeed.c` (2.6's `gl-gpu texspeed`) in the guest, info lines; `readspeed` (only when named): the read-back timing of `gl/tests/scenes_readspeed.c` (2.6's `gl-gpu readspeed`) in a 512 x 512 window, info lines; `crash`: two children that kill themselves inside a frame, the VxD's buffer objects and channels (`BO_STATS`) back to before; `generic`: no driver format and "GDI Generic" (for `GlOff` = 1 and 8 bpp); `aniso:forced`: the tab's anisotropy set to 16, the `aniso` group judged with it, the settings put back; `fsaa:forced` (or `fsaa:N`): the tab's FSAA set to 2, 4 and 8 in turn, the named groups (none: every group) on the three windows judged per sample, the settings put back; `taa:forced`: the tab's transparency antialiasing switch on with the FSAA at 2, 4 and 8, then on the `msaa:4` windows, the named groups (none: `taa`, `basic`, `attrib`, `pixel`, `depth`) judged per sample with the variant `TaaVariant` gives, the settings put back (every other run's models take the switch as found); `scenes`: every scene group and nothing else (no part that reads the screen through GDI or changes the driver's settings), for a run beside another 3D program (3.3) | none: every scene group, `pf`, `wgl`, `swap`, `share`, `copy`, `font`, `getproc`; a group or `group/name`; `msaa:N`, `pf`, `wgl`, `wgl:NAME`, `swap`, `share`, `copy`, `font`, `getproc`, `dxtspeed`, `texspeed`, `readspeed`, `crash`, `generic`, `aniso:forced`, `fsaa:forced`, `fsaa:N`, `taa:forced`, `scenes`; `bpp=N` first: the desktop at N bpp for the run (`ChangeDisplaySettings`, as a game does) | none 7494 checks, 0 failures, with `cube/mip-levels` (the reference VM, card B, 2026-12-03); `fsaa:forced` 21148 checks, `msaa:4` 7052, 0 failures (the reference VM, card B, 2026-12-03); none 7488 checks (the `taa` group's 21 with the switch off; every other group's as before), `bpp=16` 7486, `taa:forced` 3593, `bpp=16 taa:forced` 3594, 0 failures (the reference VM, card B, 2026-12-01; the same with the sharpened alpha the default, and `taa:forced` with TaaVariant 2, 2026-12-02); before the `taa` group none 7467 checks, `fsaa:forced` 21085, `msaa:2`, `msaa:4` and `msaa:8` 7031 each, `bpp=16` 7465, 0 failures (the reference VM, card B, 2026-11-30, `GL_VERSION` 1.4.0 with four texture units, the read-back buffer in system memory and the `genmip/footprint` scene); `getproc` 23 (24 at 16 bpp), `wgl` 163, `tex4` 90 (91), `core14/version` 78, each group as many as gl-gpu's base configurations, 0 failures (2026-11-27, before that scene); `pf` 32 (33) (2026-11-23); `share` 14, `copy` 17, `font` 29 (2026-11-21); `dxtspeed`: 27.3 MB of RGBA a second into RGB DXT1, 51.6 RGBA DXT1, 43.5 DXT3, 41.1 DXT5; a 256 x 256 image 9.4, 5.0, 5.9, 6.4 ms against 0.13 into `GL_RGBA8` (2026-11-23); `texspeed` and `readspeed`: info lines, their timings in `gl/design.md` 11; `scenes` 7040 checks, 0 failures (the reference VM, card B, 2026-12-01); `swap` with the tab at 4x 167; `aniso:forced` 31; `crash` 4 checks; `generic` with `GlOff` = 1 and with `bpp=8` 0 failures; all 0 failures, the settings put back (card B, 2026-11-16) |
| `glprobe` | what Windows 98's `OPENGL32.DLL` and GDI offer an OpenGL ICD, changes nothing: `OPENGL32.DLL`'s and `GDI32.DLL`'s version resources and where the ICD loader's strings (`OpenGLdrivers`, the `Drv*` names, `wgl*PixelFormat`) sit in their bytes; `QUERYESCSUPPORT` for 0x1100-0x1102 with two of nv50.drv's escapes as controls; the `OpenGLdrivers` keys and SYSTEM.INI/WIN.INI sections; every pixel format GDI describes on a `CS_OWNDC` window and `ChoosePixelFormat` for two game requests; a context on the generic format with the four `glGetString` strings and `wglGetProcAddress` of extension entry points; `GetRandomRgn(SYSRGN)` with the window, client and DC origin beside it, half covered, a quarter covered, uncovered; the time of `GetClientRect`+`ClientToScreen`, `GetRandomRgn`+`GetRegionData` and `GET_INFO`. Lines also in `C:\GLPROBE.TXT`; `done: N failure(s)` counts calls that failed (`FAIL` lines), not answers such as "absent" | none | run in the VM and on the test PC (2026-11-15, docs/ddi/runtime.md) |
| `nvinfo` | loads nv50core.vxd from its own directory, GET_INFO, a few REG_PEEKs, unloads; output on the console and `NVINFO.TXT` | `/hold` keeps it loaded 60 s | for a guest without the installed driver: with the driver installed it loads a second copy |
| `vbetest` | `drv16/vbe.c`'s mode list from a Win16 app through DPMI, then the VBIOS's VBE/DDC read (4F15h: capabilities, EDID block 0's header, maker, checksum, descriptors); sets no mode | none; `list` or `ddc` for one part | 30 LFB modes in 14336 KiB, VBE 3.00, the capture device's EDID read whole (DDC2), 18 modes after the VBIOS's second mode set since the boot (the reference VM, card B, 2026-12-03); 27 LFB modes (2026-11-01) |
| `LFBTEST` (DOS, `tools/dos/lfbtest`, the kit's `BENCH\`) | BAR3's VBE alias as a DOS program sees it: a 640x480 VBE mode with the linear framebuffer at PhysBasePtr, colour bars drawn and read back (`tools/dos/README.md`) | `[seconds] [mode]` | in a full-screen DOS box under the driver: its eight colour bars in a white frame on the screen, `PhysBasePtr = BAR3 + 1000000` in `C:\LFBTEST.LOG`, the desktop back afterwards (`docs/hw/display.md` "Framebuffer address"); `nv50tool vbe-fb` (2.3) is the same check from Linux |
| `HELLO.EXE` (`make -C tools/win98 hello-test`) | the MinGW DLL recipe on Windows 98: the probe DLL, one with a TLS directory without callbacks, one with subsystem 5.0; writes `D:\HELLO.TXT` | none | answered (2026-11-01, toolchain.md "Settled questions" 1 and 5) |

Tools that are not tests: `nvlog` (the log ring into a file), `nvset` (the
driver's settings), `iniset` (one SYSTEM.INI key for a test boot),
`regpeek`, `modlist`, `wcopy` (tools.md); the remote agent `rcagent` and
its input VxD `rcinput.vxd` are in their own repository (tools.md
"Remote control").

**Test conditions.** The gate runs use a 1024x768x32 desktop. On a 16-bit
desktop GDI reads 5- and 6-bit channels back one step high; the primary's
check calibrates for that, and `ddtest desktop` and `ddtest gdi16` pass
there (2026-11-10). Flip and Present checks judge against the measured
refresh, not 60 Hz (a monitor as primary may run 75 Hz). ddtest's and
d3d8test's vsync checks run under vsync "application" and frame limit off
whatever the settings were and put them back only at the end: a run cut
short leaves a setting stored (environment.md 5.16).

### 3.3 Running them in the VM

The short way, with the VM up at the desktop (scripts in `tools/vm/`,
output in `$OUT` = `tmp/vm`, tools.md):

    make win98 && tools/vm/cycle.sh     # deploy, restart the guest, wait for the driver
    tools/vm/gates.sh                   # the six gates: 0 failures, no FAULT line each
    tools/vm/runtest.sh d3dtest legacy  # one program, its log in $OUT
    tools/vm/dosbox-rt.sh 5             # DOS box round trips (display path changes)
    tools/vm/run3dm.sh NAME             # 3DMark2001 SE (section 4.3)

By hand:

1. `make win98`. Get the programs to the guest: `make deploy` with the VM
   off puts them into `D:\BENCH` for the next boot; for a running guest put
   them on a CD image (`xorriso -as mkisofs -J -o t.iso build/win98/ddtest
   ...`, `vmctl.py hmp "change ide1-cd1 $PWD/t.iso"`: F:, environment.md
   5.11). A new driver goes through the dev loop and a guest restart.
2. Start the program: Start > Run (`vmctl.py keys ctrl-esc r`, `vmctl.py
   type 'F:\DDTEST.EXE\n'`; send `delete` before Enter when the Run box
   may complete from its history), or through the agent:
   `tools/remote/rcremote.py --host 127.0.0.1 --port 9898 run --wait
   --timeout 600 'D:\BENCH\D3DTEST.EXE'` with the VM started with
   `VM_AGENT_PORT=9898` (environment.md 5.17). `rcremote.py` and the
   scripts that call it (`glrun.sh`) run the client of the rcagent
   checkout next to the repository; from a worktree or another place
   set `RCAGENT_DIR` to that checkout.
3. Read the result: `grep '^d3dtest:' "$DEBUGCON" | tail -1` for the count,
   `grep FAIL` for the failures. The HAL's and the driver's own lines
   (`nv50hal:`, `nv50drv:`) are interleaved there; the VxD's are in
   `$SERIAL`.
4. For pictures: `tools/vm/capshot.py` while a scene holds (gammatest's
   `HOLD` lines say when), or `tools/vm/fbdump.py` on the surface's
   logged address.

**Two 3D programs at once.** `gltest scenes` (an OpenGL context) runs
beside a loop of `d3d8test draw` (a Direct3D device), so that two
channels and their PGRAPH contexts switch under load:

    GLRUN_NOWAIT=1 tools/vm/glrun.sh gltest scenes
    tools/remote/rcremote.py --host 127.0.0.1 --port 9898 run --wait \
        --timeout 600 'D:\BENCH\D3D8TEST.EXE' draw   # again until gltest's done line

Each mode alone gives 0 failures first. The full programs do not suit a
pair: both change the driver's vsync, frame-limit and anisotropy
settings in their own checks, and gltest's `swap` checks read the screen
through GDI under the other program's window. The two modes leave those
parts out. The two programs' lines interleave in `$DEBUGCON`, also in
the middle of a line, so the done lines are counted with `grep -o
'd3d8test: done.*'`, not with a `^` anchor. The result is in
`docs/hw/bringup.md` "PGRAPH and context switching".

Keys for full-screen DirectInput programs go through QEMU's `sendkey`
(`vmctl.py keys`), an external USB keyboard and mouse on the guest's USB
bus (`VM_NETHID`, environment.md 5.13; verified with DirectInput
2026-11-14), or rcagent with `--vxd` (rcinput.vxd); the agent's default
`keybd_event` path does not reach DirectInput. `rcremote kill` posts
WM_CLOSE first and restores the desktop mode after a terminate
(`--keep-mode`: not), and quitting through the program's own menu is the
clean way. After a plain terminate of a full-screen DirectDraw program
DDHELP normally puts the desktop back, but where DDHELP goes with the
program (Motorhead in its 8-bit menu, `docs/ddi/runtime.md` 2) the
display keeps its last frame.

How the agent's input VxD works and how its interface facts were
verified (in the VM, 2026-11-13, under its earlier name nvinput.vxd) is
in the rcagent repository's `docs/design.md` and `rcinput/SOURCES.md`.
Its mouse needs VMOUSE: on the test PC, whose mouse VxD is the plain VMD,
`--vxd` gives keys only (reference-setup.md section 4).

### 3.4 Fresh install: the kit on a clean guest

What a user does with the release kit, on a copy of the VM's disk, with
nothing of the dev loop (no DEVCOPY line, no transfer disk files, no
rcagent until the driver is in). The main image is not touched: the VM
must be off while the copy is made, and the copy runs in its own
`VM_DIR` (vm.conf), so its monitor socket, logs and disks are its own.

1. `make baremetal`. With the main VM shut down (Start > Shut Down,
   as `cycle.sh` does): `qemu-img convert -O raw -l
   snapshot.name=clean-install "$DISK" tmp/freshvm/c.raw`
   (`clean-install`: Windows 98 SE, DirectX 9.0c, VBEMP at 1024x768x32,
   no COM1 change, no boot menu; environment.md 5.5).
2. The kit onto C: as on a PC with the disk mounted on Linux: `mcopy -i
   c.raw@@1M -s -Q install/out/baremetal/NVLEGACY ::/`, the agent's
   key as `C:\RCAGENT.KEY` (inert until the agent is started) and,
   since the kit does not carry the agent, the rcagent repository's
   `build/rcagent/rcagent.exe` and `build/rcinput/rcinput.vxd` into
   `C:\RCA\`; then `qemu-img convert -O qcow2 c.raw
   tmp/freshvm/win98.qcow2`. An empty 64 MB `transfer.img`
   (run-win98.sh attaches one; unpartitioned, Windows ignores it) and a
   link to the ROM file complete the directory.
3. `VM_DIR=$PWD/tmp/freshvm VM_AGENT_PORT=9898 VM_NETHID=0 VM_SOUND=none
   tools/vm/run-win98.sh`; every `vmctl.py` call takes `--sock
   tmp/freshvm/mon.sock` (its default is the main VM's socket).
4. Until the agent runs, the screen comes from the card's VRAM:
   `fbdump.py --sock ... --phys E0000000 1024 768 4096 32` (BAR1 from
   `hmp "info pci"`; VBEMP's desktop is at its base, nv50's at +1 MiB).
   Clicks with `vmctl.py click` after `hmp "mouse_set 2"`; long moves
   sometimes stop short, so check each with a dump.
5. install/BAREMETAL.md section 4 word for word. Then the agent: Start >
   Run `C:\RCA\RCAGENT.EXE /install /allow 10.0.2.2`.
6. `rcremote run --wait` of `C:\NVLEGACY\BENCH\DDTEST.EXE`,
   `D3DTEST.EXE`, `D3D8TEST.EXE`, `GLTEST.EXE basic tex pf` (results in
   the copy's `debugcon.log`: LogTo is automatic and the VM's port 0xE9
   reads back), a mode change in Display Properties, the GeForce tab,
   `NVLOG /q`, a full restart, then BAREMETAL.md section 8's way back to
   VGA and `REMOVE.REG`.

On record (reference setup, kit of commit cc0fad6, card B, 2026-11-18):
the wizard asks nothing beyond what section 4 says; the restart prompt
comes only after both Close buttons. The desktop comes back at VBEMP's
1024x768x32 (not the INF's 640x480), self-test ok. ddtest 273 lines,
d3dtest 299, d3d8test 352, `gltest basic tex pf` 349 checks (the ICD from
the INF's `OpenGLDrivers` entry, format 1 the driver's), all 0 failures,
no FAULT line. 1920x1200 (the analog monitor's native mode) offered and
set through Display Properties, kept after a full restart with POST; the
GeForce tab opened with the screen, the settings and the fan. Back to
"Standard PCI Graphics Adapter (VGA)": a 640x480x4 desktop on the VBIOS's
VGA mode, the VxD not loaded; left behind the five files in SYSTEM,
`INF\OTHER\nvlegacyNV50.INF` and the three registry entries `REMOVE.REG`
deletes (checked with `regedit /e`).

**The release's version strings in a guest** (0.9.0, the reference VM
and a throwaway copy of its disk for the INF install, card B,
2026-12-03; screens through rcagent's `shot`):

| Where | What it shows |
| --- | --- |
| The GeForce tab's About box | "nv50-legacy 0.9.0: nv50core.vxd API 9, this page API 9." |
| Explorer's Version tab | nv50hal.dll, nv50gl.dll, nv50cpl.dll and nv50.drv: file and product version 0.9.0, company nv50-legacy. nv50core.vxd has no Version tab: it carries no version resource |
| dxdiag's Display page | "Driver Version: 0.09.0000.0000 (English)" for nv50.drv (dxdiag's own format of 0.9.0.0) |
| The first log line of each file | `nv50core.vxd 0.9.0: dynamic, api 9`, `DriverInit: nv50.drv 0.9.0`, `DLL attach (nv50hal.dll 0.9.0, ...)`, `nv50gl.dll 0.9.0 loaded at ...`, `nv50cpl.dll 0.9.0 loaded in ...` |
| `GL_VERSION` as a program reads it | "1.4.0 nv50-legacy 0.9.0" (`glprobe`, through `OPENGL32.DLL`); `GL_VENDOR` "nv50-legacy", `GL_RENDERER` "nv50-legacy GeForce GTS 250 (NV92)" |
| The driver wizard (Have Disk, `C:\NVLEGACY`) | the model "NVIDIA GeForce GTS 250 (nv50-legacy)"; afterwards the Adapter page and dxdiag name the manufacturer "nv50-legacy" |
| The INF's copy | `C:\WINDOWS\INF\OTHER\nv50-legacyNV50.INF` (an install of an earlier INF keeps its own copy beside it) |
| An INF install over the current build | no question at all: the same version, so no prompt about an older or newer file; the desktop comes back at its mode after the restart |

The Adapter page's "Software version" reads 4.0: the INF's `Ver` value,
the display driver interface's version Windows asks for, not the
release.

### 3.5 Hands-on display tests on a PC

Tests that need a person at the screens: cables pulled and plugged, a
DOS game played, a picture judged by eye. They run on a PC with the kit
installed (section 7); the test PC is the reference machine
(reference-setup.md), and its results are quoted as such. The registry
switches named here are in the table of section 2.3 (and
`vxd/design.md` section 7 "Registry switches"); the kit's `.REG` files set them,
and a change of `LfbWC` or `MiniVDD` needs a restart. Logs: `NVLOG` on
the PC (section 7), `C:\VBEPACE.LOG` for VBEPACE (`tools/dos/README.md`).

**Screens plugged in while Windows runs** (hotplug by rescan, the
build with `DISP_RESCAN`). The rescan runs while the GeForce tab is
shown (every 4 s) or on `NVSET rescan`; it skips the primary's port by
design. On the test PC, with the capture device on port 1 and port 2
the primary, pulling and re-plugging the non-primary screen is seen by
the rescan (`native: rescan: port 1: digital ... -> none` and back
after 4 s) and its picture comes back; pulling the primary's screen
changes nothing (the test PC, 2026-11-19). With the second screen
plugged in after the start:

1. Start Windows with one screen on port 1, "Second screen: Same
   picture" set. Plug the second screen into port 2. Open Display
   Properties > Settings > Advanced > GeForce: within 4 s the page
   names the screen on port 2 and it shows the desktop. Expected log
   lines: `native: rescan: port 2: none screen ... -> digital screen`,
   `settings: the screens changed`, `MODE_SET -> 0 ... secondary port
   2`.
2. With the page open, pull that screen: within 8 s (two rescans with
   its DDC silent) "Port 2: nothing found", the note "only one screen is
   connected". Plug it in again.
3. The same with the screens swapped (the one left at boot on port 2,
   the other plugged into port 1): the desktop stays on port 2 and
   port 1 becomes the second screen; choosing "Port 1" as the primary
   and Apply moves the desktop.
4. An analog screen (the DVI-I to VGA adapter) plugged into the free
   port: found by its EDID, or as "a screen without EDID" by the load
   test. Pulled while it shows the desktop: one found by its EDID is
   gone within 8 s (`no answer on the DDC lines in 2 rescans in a row`)
   and head 1 goes off; one found by the load test stays listed (the
   load test cannot run on a DAC in use): turn the second screen off
   and on.

A machine without a second screen tests the same path with
`RescanTest` (section 2.3).

**The second screen in a full-screen DOS box** (`DosSecond` 1, the
default). With two screens connected, start a DOS program full screen
(a VBE game such as Duke Nukem 3D, or `VBEPACE`), once with port 2 the
primary and once with port 1 the primary: both screens show the DOS
program, and the desktop comes back on both afterwards. `DosSecond` 0
leaves the second screen dark instead. On the test PC both screens show
the DOS program with either port the primary (the test PC, 2026-11-19).

**Plain DOS against the DOS box** (`BENCH\VBEPACE.EXE`,
`C:\VBEPACE.LOG`): `VBEPACE 20 vtpnf` once from the DOS start-up entry
(no Windows, no driver) and once in a full-screen DOS box under
Windows, and compare: whether the white band flashes at the top in
phase f in plain DOS too, and whether the 33 ms flips of phases p and n
are there too. `VBEPACE 20 vf` the same way compares the frames from a
wrong display start (`DosFlip`) with plain DOS.

**The line on which the display takes the start** (`DosFlipTest`, a
test hook): set `DosFlipTest` (1, or n >= 16 for a window from line n
on), run `VBEPACE 40 vf` in a full-screen DOS box and watch the screen
(or the capture device with `tools/capture/capwatch.py`): while the
window holds the line on which the display takes the start, frames from
a wrong start come many times a second; the window that does it is the
`TEST HOOK` log line of that moment. Run it in a scaled raster too (a
VBE mode smaller than the screen). Delete the value afterwards.

**The DOS box with the mini-VDD and write-combining** (`MiniVDD`,
`DosFlip`, `DosRetrace`, `LfbWC` at their defaults):

1. `NVLOG` right after the start: the VxD's two lines `bar3: the VBE
   modes' linear framebuffer (f7000000, 16 MB): MTRR.VXD refused
   write-combining (status c0000001), trying PAT on the mapping at ...`
   and `bar3: the VBE modes' linear framebuffer: write-combining through
   PAT entry 4 (...), 4096 pages` where MTRR.VXD refuses (the address is
   the test PC's BAR3 upper half), or MTRR.VXD's acceptance, or a `[W]
   bar3:` line that says why neither works.
2. `VBEPACE 10 vm` in a full-screen DOS box: `C:\VBEPACE.LOG`'s `mem:
   rows ... ns a byte` (a few ns or less with write-combining, tens
   without) and `mem: columns`. `LFBWC0.REG` and a restart give the
   figures without it; `LFBWC1.REG` and a restart put it back. The
   test PC with it: rows 1 ns a byte (an 800x600 page in 500 us),
   columns 96 ns a byte (46 ms a page); the retrace bit 399 us long
   with CR11 (105 us without), 297 retraces in 5 s, none missed; a 3DAh
   read 1.28 us, a trapped 3D4h write and 3D5h read 3.17 us (the test
   PC, VBEPACE `vm`, 2026-11-19; `docs/hw/display.md`).
3. Duke Nukem 3D for ten minutes: judge the pace by eye and read the
   log's `from one start to the next: ... one frame x, ... two frames
   y` (the mini-VDD's flip statistics, section 2.3). The test PC: 82 %
   of the frames in one frame, 14 % in two (65 % and 28 % with the
   framebuffer uncached; `docs/compat.md`).
4. Windows' own use after it (the desktop, a Direct3D game, a DOS box
   in a window): as before the DOS game.
5. If anything is worse than without the mini-VDD's parts:
   `LFBWC0.REG` and a restart; `DOSFLIP0.REG`, `DOSRETR0.REG`; and
   `MINIVDD0.REG` for the DOS box without the mini-VDD.

## 4. Applications

### 4.1 SDK samples

`tests/sdk/README.md` is the matrix of DirectX SDK samples and their
results (the DX7.0a SDK's DirectDraw and Direct3D samples and tutorials,
the DX8.1 SDK's Direct3D samples), with where the binaries come from and
how a sample is judged. The samples reach the guest on CD images (the
reference VM keeps the DX7 SDK samples as
`$VM_DIR/downloads/dx7sdk/dx7samples.iso`). Full screen is a sample's
Alt-Enter (640x480x16), windowed the desktop.

### 4.2 Games

`tests/games.md` lists every title with its interface, what it needs and
a link to its results in `docs/compat.md`; what each game does and needs
is in `compat.md`. Games live
on the games disk (E:), CD images go in through `VM_CD` or `hmp change`
(data tracks only). Per-game handling learnt in the VM (options files,
how to quit cleanly, which keys reach a menu) is in games.md. Not
possible without KernelEx (excluded): 3DMark05, 3DMark06.

What an OpenGL game asks for is read from its files on the host before
it runs: `python3 -I tools/linux/glstrings.py --aggregate --archives
DIR...` lists per game directory the OpenGL imports, the GL entry points
and extensions named in its executables and renderer DLLs, the modules,
pixel-format and driver hints and its GL settings in .ini and .cfg files
(read-only; installers that are zip files are read in memory). The
results are in compat.md "OpenGL in the games directory".

### 4.3 Benchmarks

**3DMark2000** v1.1 (the free edition from QuickInstall's extras): the
default benchmark, 1024x768x16, 16-bit textures and Z, triple buffering,
D3D hardware T&L, 20 tests. With vsync honoured (flags 0 make the HAL wait
for the vertical blank) every test runs at the 60 Hz refresh, so that
score says the benchmark runs, not how fast the card is; compare builds
with vsync off. The scores on record and what is not run:
docs/compat.md "3DMark2000 v1.1".

**3DMark2001 SE**: the default benchmark, 1024x768x32, D3D hardware T&L,
17 tests, with `nvset vsync off` (with vsync "application" every game test
runs at the refresh: 6585-6589, useless for comparisons, 2026-11-09). The
HAL's `Profile` registry value gives a per-frame profile
(`hal32/README.md`). The scores on record (the reference VM with card
A until 2026-11-14 and card B from then, the test PC, each with its
build and conditions) are the table of docs/compat.md "3DMark2001 SE",
"Scores"; a new run adds its row there.

**How to compare builds**: on a quiet host (no capture window: capd
keeps the stream open headless; no remote desktop, nothing building;
`/proc/loadavg` below 0.5, noted with the results; host load moves the
game tests by 5-12 %, environment.md 5.19), back to back in one session
on one boot, three runs each and then the old build again, `nvset`
checked first; or, inside one boot, A/B with
a temporary registry switch between the two code paths (Motorhead's Z
lock: 127 vs 142 fps in the same race, 2026-11-13). Record `top` during
the game tests. `tools/vm/run3dm.sh` runs 3DMark2001 SE and keeps the
score; `DEPLOY_OUT` deploys another worktree's build for the other half
of an A/B.

**OpenGL: what a frame costs.** nv50gl.dll logs five lines when a context
ends: `context drew` (array and glBegin draws, vertices in the draws'
ranges, indices, program changes, constant uploads), `context copied into
the vertex ring` (KiB copied raw at the client's stride, converted, for
locked arrays with the inputs drawn from a lock's earlier copy, immediate
vertices), `the process so far` (kicks, those after a draw, the command
words kicked, ring segments, the KiB of ring handed out with the copies'
alignment), `fences waited for` (times and milliseconds by the ring, the
swap's lead, glFinish, others) and `glFinish found` (the words not kicked
yet and the kicked batches and words whose fence had not passed when it
was called: what the GPU still had to do). Divided by the glFinish calls
(a frame each in the games here) they are the per-frame tables of
docs/compat.md; `K` is 1024. A wait that grows when the CPU's time
shrinks says the frame is the GPU's. The profile beside them:
`tools/vm/eipsample.py --hz 100` started at a debugcon line inside the
timed part (the ICD's 512th swap, the HAL's first `flips: 600`; Unreal
Tournament 2003's fly-by lasts about 12 s, not its 77 s of game time),
runs added up to 1000 samples or more, its `--out` file kept,
`tools/win98/modlist` for the guest's modules, an unstripped link of the
same build for the names and `i686-w64-mingw32-objdump -d` of the hot
addresses, read before a function's share is given a cause; the HAL's
`Profile` 1 for Direct3D. When frame rates move less than the noise, the
ICD's counters in a context's last log lines (`context drew`, `the
process so far`) show whether a change did what it claims.

## 5. Golden images and references

There are no golden images: comparisons against Windows XP with
NVIDIA's driver on the same card were planned
(`tests/golden/<sample>/<res>.png`, judged by `tools/capture/compare.py`
with a threshold; `tests/sdk/README.md` "How they are judged"), and
neither the directory nor any capture from XP exists (docs/open-points.md). The DirectDraw, Direct3D and DX8 gates were
judged by photos of the monitor, capture frames and `fbdump.py` frames,
by eye at the gates, and, pixel by pixel, by the test programs: d3dtest
compares against DX7's RGB software device and the runtime's software
T&L, or against values computed on the CPU where the RGB device is not
exact. The DX7 reference rasterizer is not installed (the SDK ships only
its symbols, so `enablerefrast.reg` finds nothing), and the DX7 runtime
has no switch that hands an application the RGB device in place of the
HAL: a game without a software renderer has no reference in the VM. The
comparison PC (a Radeon X800 Pro, reference-setup.md) serves as a
reference for 3DMark2001 (2026-11-09).

## 6. Reading the evidence

| Source | What is in it |
| --- | --- |
| `$SERIAL` (COM1) | nv50core.vxd's log: `[E]`, `[W]`, `[I]`, `[D]` lines; fence timeouts with the PFIFO/PGRAPH dump (rule 7); interrupts; mode sets; the fan (`therm:`) |
| `$DEBUGCON` (port 0xE9) | `nv50drv:` (nv50.drv's debug build), `nv50hal:` (the HAL), `gl:` (the ICD), the test tools' lines, rcinput.vxd's pre-call lines; QEMU truncates it at each start. After a program ends, the HAL's `census: pid P ... has ended` and `... 5 s later` lines say what it still holds of it (`hal32/design.md` section 1) |
| `C:\NVLOG.TXT` (`nvlog`) | the driver's record of the last start (from the registry, also without the VxD) then the VxD's ring: its own lines with seconds since load, plus the others' when `LogTo` sends them there; the log on a PC |
| `C:\BOOTLOG.TXT` | every VxD and 16-bit driver load of a boot; `LoadFail` lines for a refused driver (environment.md 5.9) |
| `C:\RCAGENT.LOG` | the agent's requests and rcinput.vxd's post-call lines |
| capshot / camshot / fbdump PNGs | the picture: scaled and compressed (capture device), photographed (webcam), or exact from VRAM (fbdump) |
| the QEMU monitor | registers, guest memory, BAR0 of a running guest (environment.md 5.15) |

Things that hide evidence: the HAL logs within a budget (in a long
session its texture lines stop, and the flip statistics are capped at six
lines a chain); a game's own log may be cut short unflushed (Deus Ex's at
4096 bytes); `vmget.sh` reads stale data for files written in the current
boot; the capture device's first second is its no-signal picture. A hang
with the guest CPU idle in HLT and no fence-timeout line is not a HAL
wait: every HAL wait spins with a 2 s timeout and logs, client fence
waits are capped at 10 s, so such a hang waits elsewhere (USER/Win16
lock, audio, the application).

Findings go into the topic documents (`docs/hw/`, `docs/ddi/`,
`compat.md`) with the date and how they were verified; the raw evidence
stays outside the repository (environment.md 5.20).

## 7. Bare metal

How to install and test on a real PC is `install/BAREMETAL.md` (the
kit's `GUIDE.TXT`); the PC side of a setup is environment.md section 6.
The kit (`make baremetal`) ships `DDTEST`, `D3DTEST`, `D3D8TEST`,
`GLTEST`, `GDIBENCH`, `DISPROBE` (dispprobe in 8.3), `XMMTEST`, `GLPROBE`, `REGPEEK` and
the DOS tools `PCIDUMP`, `VGATEST`, `LFBTEST`, `VBEPACE` in `BENCH\`; on
a PC their lines go into the VxD's ring and `NVLOG` collects them with
the driver's. A run on a PC: `NVLOG /clear`, the program, `NVLOG /q`,
then fetch `C:\NVLOG.TXT`. Driving the PC from the host goes through
`rcagent`/`rcremote` over the LAN (environment.md section 6; shots see
only what GDI sees, so full-screen tests need the capture device or a
camera); new driver files go in through `tools/remote/winupdate.sh`.
What is most likely to differ on real hardware is listed in
BAREMETAL.md section 10. The test PC's runs are in `docs/compat.md` and
`docs/gates.md`.
