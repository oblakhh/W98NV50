# Testing

Four kinds of tests, from cheapest to most expensive:

| Level | Runs where | Entry point | Needs |
| --- | --- | --- | --- |
| Unit and integration tests, toolchain checks | Linux | `make test` | GCC, Python; Open Watcom and MinGW for their checks |
| Card tests | Linux, the card on vfio-pci | `make hw-test`, `build/nv50tool`, `build/shader-gpu` | the card, the VM off |
| Guest test programs | the Windows 98 VM with the card passed through | `ddtest`, `d3dtest`, `d3d8test`, `gdibench`, ... | `make win98`, the VM |
| Applications | the VM (later the bare-metal PC) | SDK samples, games, 3DMark | the guest, the owner's eyes for sign-offs |

The convention at every level: a check prints one line, a failure says
FAIL, and a run passes with **0 failures**. Check counts grow as checks are
added, so a run is judged by its failure count and compared with the
previous run's line count, not with a fixed number. Caps follow passing
tests (rule 1): a feature is advertised only once a test of it passes.

Building is in [build.md](build.md), the host and VM in
[environment.md](environment.md), each program's status in
[tools.md](tools.md). Dates in parentheses are evidence; "STATUS.md
<date>" names the entry of that date in the dated hardware log.

## 1. `make test`

No hardware, no `ref/` needed. It builds everything (`make all`) and runs,
in this order:

1. `gen-stale`: the register-header generator's unit tests
   (`core/hw/gen/test_gen_regs.py`), then a fresh generation into
   `build/gen/` diffed against the committed `core/hw/*.h` ("core/hw/X is
   stale: run make gen" on a difference), and the GL entry table
   regenerated from `gl/gen/gl11.in` and `gl_impl.in` into
   `build/gen-gl/` diffed against `gl/gen/gl_entries.[ch]` ("run make
   gen-gl").
2. Every test binary, each with `NV50_TRACE_DIR=build/traces`; each prints
   its checks and `ok`, or fails with a non-zero exit, which stops the run:
   - **core** (`core/tests/`, the MMIO-function core over the fake OS layer
     `fake_os.c`): `test_bios` (the VBIOS tables and init-script
     interpreter against a synthetic ROM and the committed listing of the
     card's scripts), `test_clk` (clock read paths, the VBIOS performance
     table), `test_comptag` (compression tags), `test_ctxprog` (the
     generated context program), `test_cursor` (hardware cursor image
     conversion), `test_disp` (the display engine's push buffer and head
     timing maths), `test_edid`, `test_fifo` (instance memory, RAMHT,
     RAMFC, DMA objects, channel table, run list, decoded with rnndb),
     `test_logring` (the VxD's log ring), `test_mmu` (page tables against
     rnndb's fields), `test_msaa` (the multisampling model against Mesa),
     `test_native` (the native display path behind the api.h calls),
     `test_owner` (buffers of a destroyed process), `test_chanown` (its
     channels: CHAN_OWN, the reclaim once the GPU is idle on them, a live
     owner's never touched), `test_screen` (SCREEN_GET/SCREEN_SET: what
     a report must be, when the display stops being Windows'),
     `test_scanout` (the
     CRTC start writes of the VBE modes), `test_settings`, `test_therm`
     (fan control), `test_trace` (records the core's register sequences for
     the golden traces), `test_vram` (the first-fit heap);
   - **integration** (`core/tests/sim/`, the real core over the simgpu
     device model, which was written from envytools' documentation without
     reading the core): `test_sim_bringup` (nv50tool's bring-up checks),
     `test_sim_faults` (deliberate errors through the interrupt paths),
     `test_sim_stress` (`nv50tool stress`, round-limited; prints its
     pushbuffer wraps);
   - **shader** (`shader/tests/`): `test_aps` (3DMark2001's Advanced Pixel
     Shader water through the back end), `test_asm` (the test assembler
     against Microsoft's token streams), `test_d3dtok` (token constants
     against MinGW's `d3d9types.h`), `test_ff` (fixed-function generators
     against an independent reference and Windows-recorded results),
     `test_ffkeys` (since phase 8 G10 also the digest of what 4200
     Direct3D states compile to, recorded before G10's OpenGL key fields:
     a change of the generators for OpenGL must keep it), `test_ff_nv50`
     (fixed function through the NV50 back end and the ISA simulator;
     both run OpenGL's fog distance since G10, and since G21 OpenGL's
     lighting (88 vertices against GL 1.1 2.13.1: every light type,
     viewers, the spot's cone, the single colour, a long normal) and
     coordinate generation (72 vertices against 2.10.4 and the cube map
     extension: every mode per component, texture matrices); `test_ffkeys`
     checks `ff_gl_vertex`'s canonical rules and the bad keys of
     `gl_light` and `tc_glgen`), `test_fixtures` (the hand-derived fixtures in
     `shader/tests/fixtures/`, README there), `test_internal` (the HAL's
     internal programs), `test_interp`, `test_ir`, `test_nv50` (key
     listings, direct-IR ops, 3000 random programs in the simulator),
     `test_nv50_fixtures`, `test_robust` (malformed streams and a fuzzer);
   - **pushbuf**: `test_pb`, `test_pb_nv50`, `test_g3d_cb`,
     `test_g3d_cb_update`, `test_g3d_tex` (the texture layout, TIC and
     TSC entries of `g3d_tex.c` against Mesa's nv50 restated, and GL's
     filter and wrap parameters);
   - **HAL pieces on Linux** (`hal32/tests/`): `test_hidx`, `test_hown`, `test_idx`,
     `test_legacy`, `test_texconv`, `test_texmap` (texture.c's layouts,
     TIC and TSC words and zpass.c's depth entries before and after
     phase 8's step G3, word for word, with the old outputs' digests;
     `tex_old.h` is the old code), `test_vtx`, `test_zconv`;
   - **simgpu's own tests**: `test_simgpu_fifo`, `test_simgpu_gr`,
     `test_simgpu_mmio`, `test_simgpu_vm`;
   - **the OpenGL driver** (`gl/tests/`, phase 8 G1), over `fake.c`, an
     OS layer whose channel decodes every submission and carries out the
     3D clears and the 2D blits on the buffers (pitch-linear, or
     block-linear in every tile mode, 1, 2 or 4 bytes a pixel): `test_gl_util` (the log
     formatter, sqrt and sin/cos without libm against libm),
     `test_gl_table` (the generated table against `gl/gen/gl11.in`, the
     stubs' error and log line, the strings, no extension),
     `test_gl_state` (initial values and errors through glGet, every
     emitter's methods: the y-flipped viewport, scissor rows, faces,
     depth, stencil, blending, masks, clears; context and drawable
     switches), `test_gl_matrix` (the matrix entries against GL's
     formulas, the stacks; the fixed-function vertex program in the
     interpreter with ffmap's constants), `test_gl_imm` (immediate mode
     for all ten primitive types, the ring layout, ffmap's keys),
     `test_gl_read` (glReadPixels in every colour format, both types and
     every alignment at BGRA8 and B5G6R5, the copy out),
     `test_gl_scenes` (every card scene through gl/ without a GL error;
     the clear scenes pass on the host), `test_gl_tex` (G5: texture
     names, every storage format from every client format and type
     where `g3d_tex` puts each level, the unpack alignment, sub-images,
     completeness, the environment's five modes on six base formats
     through the generated pixel program in the interpreter against GL
     1.1's table 3.11, the TIC/TSC entries and bindings, `GL_CLAMP` with
     and without `GL_OPT_CLAMP_SPEC`, the TIC cache going round its 2048
     entries, deferred frees, `gl_drv_share`; G8: `GL_BGR_EXT` and
     `GL_BGRA_EXT` texels), and since G8 `fake.c` carries out every
     draw's vertex fetch (what each attribute delivers for each vertex,
     from the arrays and constants the methods bound): `test_gl_arrays`
     (every position, colour and texture coordinate format and type of GL
     1.1, packed and strided, drawn by `glDrawArrays`, `glDrawElements` of
     the three index types and `glDrawRangeElements`, each fetched vertex
     against a reference from 2.8 and table 2.6; `glInterleavedArrays`,
     `glArrayElement`, the queries and errors, the locked copies of
     `GL_EXT_compiled_vertex_array` made once and made again when they
     must be, draws too large for the ring in pieces), `test_gl_mtex`
     (each texture unit's state, every pair of environment modes on every
     pair of base formats through the generated pixel program with two
     textures in the interpreter against table 3.11 applied twice, a draw
     with both units, `glClipPlane` against an inverse computed apart and
     the clip distances in the interpreter). The G8 tests run with
     `GL_OPT_EXT_TEST`: the extensions are pending in `caps.c` (rule 1).
     G10: `test_gl_fog` (glFog's state, forms, queries and errors; the
     keys a fogged draw gets; 810 fragments of triangles under a rotated
     modelview and a frustum, across the eye plane under glOrtho, after
     two texture units, with start == end and density 0, the vertex and
     pixel programs in the interpreter, the inputs interpolated with the
     clip w's, against GL 1.1 3.10's formulas on each fragment's own eye
     position; GL_NV_fog_distance's three modes under `GL_OPT_EXT_TEST`
     and its enums refused without), `test_gl_aniso`
     (`GL_TEXTURE_MAX_ANISOTROPY_EXT` per texture and the limit, every
     `glGetTexParameter` answer, the TSC field a draw binds for 1 to 16
     and for point minification, the driver's forced level through the
     fake's `gl_os.aniso`), `test_gl_state` also glHint's log line for a
     mode gl/ does not follow.
     G18: `test_gl_combine` (the combine environment's state of each
     unit, glTexEnv and glGetTexEnv of every parameter, the errors, all
     of it refused without the extensions; which stage operation and
     shift each function takes at each scale; 26494 random environments
     on one and two units, combine4 among them, over the six base
     formats through `ffmap.c`, the key builder and the pixel program in
     the interpreter against a reference written from the extensions'
     text; Unreal Tournament's three environments; the LOD bias's state
     and the TSC field a draw binds for each unit), `test_gl_texlod`
     (`GL_SGIS_texture_lod`'s four parameters, completeness under a base
     and a maximum level, the TIC entry's first and last level and the
     TSC's clamp; `GL_CLAMP_TO_EDGE` in the TSC, also under
     `GL_OPT_CLAMP_SPEC`), `test_gl_table` also the log line of the
     first GL error of an entry. `test_ff` and `test_ff_nv50` run the
     pixel generator's OpenGL fields since G18: every operation at every
     pair of stage shifts (1125 cases) and the two four-argument
     operations over every selector (88 cases) against the reference.
     G21: `test_gl_light` (glLight,
     glLightModel, glMaterial, glColorMaterial: tables 6.9-6.11, the
     forms, queries and errors, the colour material's tracking; the keys;
     336 lit vertices of the generated vertex program in the interpreter
     against GL 1.1 2.13.1 written in the test (every light type, a
     directional light with a cutoff, local and infinite viewer,
     GL_NORMALIZE under a scaling modelview, the colour material's five
     modes, spot cones, eight lights); the wide immediate layout's normals
     and normal arrays of every type through the fake's fetch; GL_MAX_LIGHTS
     only under `GL_OPT_EXT_TEST`), `test_gl_texgen` (glTexGen per unit;
     the keys; 288 vertices' coordinates against 2.10.4 and 2.10.2: every
     mode, mixtures, affine and projective texture matrices, q in the
     source; 60 fragments of a projected triangle sampled by the pixel
     program at s/q, t/q; the widening of a primitive at a q other than 1,
     arrays of four components), `test_gl_cube` (GL_ARB_texture_cube_map:
     nothing of it unless reported or pending; the state, errors and cube
     completeness; each face's texels where `g3d_tex`'s cube layout puts
     them after the fake's blits; the TIC entry of target CUBE and the
     clamping sampler; 320 samples through the interpreter, given and
     REFLECTION_MAP/NORMAL_MAP coordinates, against the extension's face
     and texel table), `test_gl_util` `gl_powf` against libm,
     `test_gl_arrays` the four components of texture coordinate arrays.
     G22: `test_gl_light` also `GL_EXT_rescale_normal` (the enable,
     refused unless reported or pending; 108 lit vertices under a uniform
     scale and under a scaling, shearing modelview; the vertex key
     unchanged by it: 444 lit vertices in all), `test_gl_cube` also
     `GL_TEXTURE_WRAP_R` (kept per object and answered with the cube map
     extension, refused without), `test_gl_arrays` also the kick after the
     draw that fills `GL_KICK_WORDS` of commands (a small draw stays in
     the batch).
     G11: `test_gl_fsaa` (the driver's forced FSAA through the fake's
     `gl_os.fsaa`; `fake.c` clears every sample of a multisampled target
     by MULTISAMPLE_MODE and carries out the 2D engine's bilinear blit):
     at 0, 2, 3, 4 and 8 and BGRA8 and B5G6R5 the buffers' kinds, sizes
     and compression (core/msaa.h's, the 8x intermediate, Z32_S8_X24 at
     the level), the targets in elements, MULTISAMPLE_MODE and _ENABLE,
     the screen scissor in pixels; scissored clears of every pixel read
     back exactly after the resolve; samples written by hand resolved to
     each pixel's own mean within 1 (core/msaa.c's parameters: a phase
     off by half an element fails); depths read as the mean of the
     samples, stencil as the centremost sample, a part as unsigned
     shorts; one resolve a picture (none for a second read or present
     with nothing drawn, one after a draw); the fallback (a budget that
     leaves no room for 8x gives 4x, none for any level 1x, BO_ALLOC
     refusing kind 0x79 gives 4x with the attempt's buffers freed, 2100
     pixels across at 8x gives 4x, a resize taking the setting as it is
     then with the old buffers counted free).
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
   `tools/remote/test_shim.py` (the shim that runs the nvagent
   repository's client: arguments, exit code, the missing-client message;
   the client's own protocol test is that repository's `make test`) and
   `tools/linux/tests/test_glstrings.py` (glstrings.py, phase 8 G15, on
   PE32 and PE32+ files the test builds byte by byte: import, delay-import
   and export tables, a version resource, ASCII and UTF-16LE names, the
   filter's false positives, an overlay, a zip inside the image and one
   after it, a .pk3, a directory walk, the command line's Markdown, JSON
   and baseline; on a DLL linked by MinGW against opengl32 when
   `i686-w64-mingw32-gcc` is installed, "SKIP" otherwise; every PE32
   import table also read with `check_imports.py`'s parser and compared;
   files in `build/test_glstrings/`).
8. `make watcom-check` and `make mingw-check` (build.md; each prints SKIP
   when its compiler is missing).
9. `ddi_layout_check.sh --layout-only` (the DDI headers' compile-time
   layout checks under MinGW; "skipped" without MinGW).

It ends with **`all tests passed`**. With Watcom and MinGW installed there
is no SKIP line except srccheck's when `ref/linux` is absent. Run on
2026-11-14 (51 test binaries; watcom-check: 27 probes, 49 of 49 portable
files, api.h 40 structs / 550 values identical across six compiler
columns, `nv50core.vxd` 207540 bytes; mingw-check: "hellodll.dll: 9
imports from 2 DLLs ok"): passed.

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
  session (`nv50_core_open` resets the BAR registers the VxD leaves in VM
  mode, since 2026-11-08) or from nouveau. After Linux-side display
  experiments or a crash, recover first (environment.md 4.5).
- Access to `/dev/vfio/vfio` and `/dev/vfio/<group>`: root, or the
  `nvlegacy` group that `host-setup.sh` sets up.
- `RLIMIT_MEMLOCK` (`ulimit -l`) large enough for the pinned pages: a
  failing `VFIO_IOMMU_MAP_DMA` logs "pinned: MAP_DMA: ... (RLIMIT_MEMLOCK?)";
  raise the limit.
- `NV50_PCI=0000:01:00.0` selects the device; by default the first
  NVIDIA VGA device bound to vfio-pci.
- `journalctl -kf` in a second terminal (AER and DMAR lines, environment.md
  4.3).

### 2.2 `make hw-test`

Builds `build/nv50tool` and `build/shader-gpu` and runs
`tools/linux/hw-test.sh build/nv50tool build/shader-gpu`, stopping at the
first failure:

| Step | Command | What |
| --- | --- | --- |
| phase 0 gate | `nv50tool info` | BOOT0, chipset, VRAM, BAR1 over VFIO |
| | `nv50tool vram-test` | 1 MiB written and read back through BAR1, no engines |
| S0 | `shader-gpu smoke` | a triangle from our vs_1_1/ps_1_1 at BGRA8 and RGBA32F |
| S1-S3 | `shader-gpu fixtures` | every shader fixture on the 3D engine against the interpreter and the simulator |
| S4 | `shader-gpu ff` | the fixed-function suite and its linked VP -> FP chains |
| S4 | `shader-gpu nv50` | test_nv50's direct-IR and 3000 random programs, the linked vs_1_1 -> ps_1_4 pair |
| T10 F1 | `shader-gpu msaa` | multisampling and the 2D resolve against the sample-table model |
| C2 | `shader-gpu comp render write2d exhaust stale` | colour compression tags |
| C4 | `shader-gpu comp zeta single` | compressed Z32 / Z32_S8_X24 at 4x/8x in the mode the HAL uses (DOUBLE on Z32_S8_X24 traps: not run) |
| Z lock | `shader-gpu zconv check` | the HAL's 16-bit Z conversion on the card, pixel for pixel |
| phase 8 G1, G5, G8, G9, G10, G18, G21 | `gl-gpu` | gl/ on the card: the GL scenes `basic`, `xform`, `raster`, `read` (with G9's `read/depth`, `read/stencil`), `tex`, G8's `arrays`, `cva`, `mtex`, `envadd`, `clip`, `stencil`, `bgra`, G9's `lists` and `compat`, G10's `fog`, `fogdist`, `aniso` and G18's `combine`, `combine4`, `lodbias`, `texlod`, `edge`, G21's `light`, `material`, `texgen`, `texmat`, `cube` (981 checks, 2026-11-16) at 64x48 and 67x53 BGRA8 (d24s8) and 67x53 B5G6R5 (d16), then `present`, then `tex/wrap` under `GL_OPT_CLAMP_SPEC`, then `aniso` under the forced anisotropy 16 (2.6) |

It ends with **`hw tests passed`** (2 min with gl-gpu, 2026-11-15). `shader-gpu bw` and `zconv time` stay
out: they print numbers that move with host load and judge nothing. A
new card test joins `hw-test.sh` only after its first card run was clean.

Results on record: the phase 4 gate run (info, vram-test, smoke,
fixtures, ff, nv50) took **22 s** (2026-11-03): fixtures 160 of 160
bit for bit, ff 8110 checks / 3394 program runs / 1103 linked chains,
nv50 3027 runs plus 24 linked draws, 0 failures. The duration with the
later additions is not recorded. Latest complete runs: 2026-11-08 (right
after a VM session: every suite passes; fixtures 175 of 179 match, 4
skipped for fragment 1/w != 1) and 2026-11-10 (after a VM session, every
suite as before, "hw tests passed").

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
| `vbe-fb` | where the VBE modes' PhysBasePtr (BAR3 + 16 MiB) points before and after `init`: 4096 words at six offsets against BAR1 and, where the carve-out reaches past BAR3 + 16 MiB (a core without the VBE alias), against instance memory through the PRAMIN window; a last line per pass says whether BAR3 + 16 MiB is VRAM 0 at all six (docs/hw/display.md "Framebuffer address") | reads only; runs `init` |
| `storm-state` | test only: leaves the card as the frozen boot's reproduction found it (a BAR fault pending, PMC_INTR_EN = 1, the BARs in VM mode, no fini), for `tools/vm/poststate.py` and a VM start (docs/hw/display.md "What survives the VM's POST"); undo with any command that runs to its end, soon: the host's line has no handler | yes |
| `init` | full bring-up through PGRAPH (`nv50_core_init`), a summary | yes |
| `chan-test` | init, a channel, M2MF/2D/3D bound, three fence round trips | yes |
| `fill-test` | init, a 2D solid rectangle into a 256x64 A8R8G8B8 buffer, every pixel read back | yes |
| `copy-test` | init, 200704 bytes through M2MF in two chunks, compared | yes |
| `sysmem-test` | init, M2MF through pinned host memory and a pushbuffer segment fetched from host memory | yes |
| `stress [seconds] [seed] [faults]` | the phase-1 stress test (2.4) | yes |
| `bios-trace [--rom f]` | dry run of the VBIOS POST scripts, a nouveau-style trace on stderr; with `--rom` no card is needed | no |
| `post [--force]` | the VBIOS init tables and DCB display scripts as nouveau runs them at device init, only when CR00/CR1A say the card was never POSTed; `--force` runs them anyway | yes |
| `disp-probe [--save prefix]` | DCB outputs, connectors, EDID over our I2C (`--save` writes each port's EDID) | DAC load detection |
| `disp-state` | PDISPLAY status and the core method mirror | no |
| `disp-init [--dump f] [--hold s]` | brings up the EVO core channel (also the recovery of environment.md 4.5) | yes |
| `disp-ports` | init, then what is on each port (API 9) | yes |
| `disp-set ...` | a native mode with a test pattern, scaling, LUT, cursor, a second head (options in the usage line) | yes |
| `native-set ...` | the VxD's own display sequence through the api.h calls (primary, secondary, scaling, refresh, `--identify`, `--release leave\|fini\|full`) | yes |
| `disp-reset` | nouveau's PDISPLAY reset alone (the POST's 0x3c3 sequence: VPLLs parked, PMC_ENABLE bit 30 off for 10 ms), the state before, 0x610200/0x610030/0x6194e8/0x610010 after; unmeasured (docs/plans/display-recovery-plan.md 12.3, M1/M2), last in a session | yes |

The display recovery's test hooks (docs/plans/display-recovery-plan.md
section 9; `core/disp/disp.h` `nv50_disp_hooks`), with `disp-set` and
`native-set`: `--fail-init N` (the init fails after step N: 1 memory, 2
the registers, 3 the core channel), `--skip-super N` (the next N
supervisor requests dropped: a lost interrupt; at stage 1 it makes the
engine busy for good, so only as a session's last test), `--fail-set N`
(the next N mode sets fail before they push: the ladder's rungs and
give-up B on a healthy engine), `--early-take` (the next core init takes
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
stage 2 or 3 is recoverable, a lost stage 1 is not). In the VM and on a PC the
same through the registry, DWORDs under `HKLM\Software\nvlegacy\nv50`
that nv50core.vxd reads at every MODE_SET: `DispTest` = kind << 8 |
count, armed once per value (the same value again does nothing; delete
it after the test: it arms again at the first mode set of the next
boot), kind 1 `fail_set`, 2 `early_take`, 3 `fail_init` at step count
(1-3) for one init, 4 `skip_super`, 5 `stick_intr`, 6 the storm guard's
count x 1000 passes; `DispFallback` 0, 1 or 2 as `--fallback`, read every
time. Each arming is a `disp: DispTest ... TEST HOOK armed` line.

`RescanTest` (a DWORD in the same key, read at every `DISP_RESCAN`):
port 2's DAC load test answers its value, so a machine without a second
screen can plug one in: with 1 the next rescan (`NVSET rescan`, or the
GeForce tab shown) finds "a screen without EDID" on port 2 and, with the
second screen on, nv50.drv sets the mode again with head 1 on DAC2
(`settings: the screens changed`, `MODE_SET -> 0 ... secondary port 2`);
the value deleted, `NVSET secondary off`, `NVSET rescan` (the DAC's own
answer: nothing) and `NVSET secondary on` take it away again. Run in the
VM on 2026-11-18 from both the tab and nvset, two DOS box round trips
with head 1 up in between, every MODE_SET 0. nvset's lines are in the
debugcon log (`nvset:`), the tab's too (`nv50cpl: rescan:`).

The mini-VDD's switches (`vxd/minivdd.c`, docs/plans/minivdd-plan.md),
DWORDs in the same key: `MiniVDD` (0: nothing is registered with the
VDD, the DOS box as before 2026-11-19; read when Windows starts),
`DosSecond` (a second screen in a full-screen DOS box: 1 the same
picture, its output put onto head 0 before the VBIOS's mode set; 0 dark)
`DosFlip` (1: a DOS program's display start in a VBE mode written as
one; 0: the VBIOS's three writes) and `DosRetrace` (1: port 3DAh's
retrace bit lasts 15 lines in such a program, by CR11; 0: as the VBIOS
set it; needs `DosFlip`), the last three read at every MODE_SET (a DOS
box round trip applies a change; one `minivdd: DosSecond ..., DosFlip
..., DosRetrace ...` line when they changed). `LfbWC` (0: the VBE
modes' linear framebuffer, BAR3's upper 16 MiB, stays uncached; else
MTRR.VXD is asked for write-combining over it when the VxD loads and,
where it refuses (the VM, the test PC), the PAT bit is set on the VxD's
mapping of it, which is the DOS program's too: `bar3: ...` lines, then
the CPU's memory types, `mtrr: ...`; `VBEPACE`'s phase `m` shows it in
its rows, 0.8 ns a byte against 42 in the VM). `DosFlipTest` is a test hook (`vxd/minivdd.c`
`flip_test_window`): it splits the display start's two halves 40 us
apart while the line counter is inside a window that moves every 4 s
(1: 64 lines through the whole raster; n >= 16: 8 lines from line n on,
over 64 lines), each window a `TEST HOOK` log line, to find on a screen
the line on which the display takes the start: under `VBEPACE 40 vf` the
frames from a wrong start come many times a second while the window
holds it. Delete the value afterwards; it is taken up and dropped at a
MODE_SET. In the VM `tools/vm/nvreg.sh NAME
VALUE|del` sets them through nvagent; the kit has `MINIVDD0.REG`,
`MINIVDD1.REG` (the four deleted: the defaults), `DOSFLIP0.REG`,
`DOSRETR0.REG`, and `LFBWC0.REG` / `LFBWC1.REG`. What
to look for in the VxD's log: `minivdd: VDD 400: dispatch table at ...,
62 entries; 12 function(s) registered` at the start; at every switch to
full screen `minivdd: PRE_HIRES_TO_VGA: display released for the VBIOS
before its mode set (0)` and, at each of the four switch calls, who
drives what (`DAC a b c SOR d e`: the armed owners, bit 0 head 0, bit 1
head 1); for a DOS program in a VBE mode `minivdd: flip: vm ... set VBE
mode ...` and at its end four lines: the starts written as one, the
ones written late and the longest wait for CR35; where the raster was at
each start and how many came through INT 10h 4F07h (by BL) or without
(the protected-mode interface); the times from one start to the next
(one frame, two frames); the starts by value with their counts, how
many repeated the one before or left the order first seen; then the
VBIOS's writes as trapped. `VBEPACE`'s phase `m` gives the linear
framebuffer's speed in ns a byte.
`VBEPACE`'s phase `c` writes CR0C/CR0D alone (two starts written late,
then `its low bytes are written at once`, and held again when a phase
with CR35 follows). `tools/vm/dosbox-rt.sh` counts the releases;
`DOSBOX_PICTURE=0` runs it on a card without a screen. `VBEPACE` (tools.md)
in a full-screen box measures the trap's cost (phase f's call length and
phase v's "a 3D4h write and 3D5h read", with `DosFlip` 1 and 0); in the
VM its return to the window can end in the VM's own fault at C000:FFFF
(environment.md 5.7).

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
before our code, docs/hw/):

    NV50_DEBUG=1 build/nv50tool info        # chipset NV92, VRAM 1024 MB (usable 1022), BAR1 256 MB, exit 0
    NV50_DEBUG=1 build/nv50tool vram-test   # 1 MiB at VRAM 0x1000000 through linear BAR1, 0 mismatches
    NV50_DEBUG=1 build/nv50tool init        # instmem 32 MiB at the top (the last 1 MiB left to the VBIOS), ctxprog 259 words, context 66700 bytes
    NV50_DEBUG=1 build/nv50tool chan-test   # M2MF 5039 / 2D 502d / 3D 8297 on subchannels 0/1/2, fences 1-3
    NV50_DEBUG=1 build/nv50tool fill-test   # rect (16,8)-(200,40) in 256x64, 0 wrong pixels
    NV50_DEBUG=1 build/nv50tool copy-test   # 0 wrong words, no DMAOBJ_LIMIT fault

The expected lines are those of the first run on the card (2026-11-01,
kernel log clean). Every fence wait has a timeout that logs PFIFO and
PGRAPH state first (rule 7, `nv50_dump_hang_state`); keep that output with
any finding. Rule 6 holds for anything done by hand too: the first 256
KiB and the last 1 MiB of VRAM belong to the VBIOS.

### 2.4 The stress test and the 1 h criterion

`nv50tool stress [seconds=60] [seed=1] [faults=1]` (DESIGN.md test levels,
"Core": fills, blits, memory copies, fence stress, map/unmap,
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

The phase 1 criterion was met with `nv50tool stress 3600 3 1`
(2026-11-01, 14:38-15:38): 36404 rounds, 123733 fills, 123002 blits,
122773 M2MF copies, 122803 fence bursts (2028957 fences), 30719 full
verifications (1221 Mpx drawn, 3849 MB copied), 6266 wraps of the 4 KiB
ring with 15154 waits for the GPU, 1138 channel re-creates, 2275 buffer
re-allocations, 1517 injected faults (506 CACHE_ERROR, 506 DMA_PUSHER, 505
M2MF VM faults) each handled as intended, exit 0, no DMAR or AER line.
The only error lines are the faults' own logs.

### 2.5 shader-gpu

`build/shader-gpu COMMAND` runs the compiler's programs on the 3D engine
(`shader/tests/gpu/README.md`, which lists the plan steps S0-S5 and their
results):

| Command | What |
| --- | --- |
| `smoke` | S0 triangle |
| `fixtures` | every fixture program |
| `ff` | fixed-function suite and chains |
| `nv50 [-v] [first count]` | test_nv50's programs; `nv50 link` the linked pair |
| `filter`, `cube`, `tri` | probes of filtering weights, cube faces, volume textures |
| `assume [exit\|cbound\|cube\|zerowins\|texmask\|texinf\|texwrap\|texraw]` | the ISA simulator's model assumptions, measured |
| `rtcopy` | the 2D engine's block-linear <-> pitch copies |
| `msaa [2\|4\|8]` | multisampling |
| `bw` | bandwidth baseline: clocks, 2D fill and copy GB/s, full-screen quads at 1x-8x (numbers only) |
| `comp [4\|8] [render\|write2d\|exhaust\|stale]`, `comp zeta single\|double` | compression |
| `zconv [check\|time]` | the 16-bit Z conversion |

Debugging switches (environment): `GPU3D_TRACE=1`, `GPU3D_CODE_RING=bytes`,
`GPU3D_CODE_START=vp,fp`, `NV50_GPU_POISON=v` with
`NV50_GPU_POISON_REG=n`, `NV50_GPU_TEXDUMP=1`, `NV50_GPU_KILLDUMP=1`,
`NV50_GPU_INSERT=w0:w1,...`, `FF_GPU_DUMP=n` (failing runs' code words in
`build/ff-gpu-fail-N.words` for envydis), `FF_VERBOSE`, `TRI_DUMP`,
`TRI_VERBOSE`, `NV50_DEBUG`. Pitfall seen on the card: registers keep
what earlier programs, even earlier processes, left in them, so a test
that expects a leftover-free register file can pass by accident
(2026-11-03).

### 2.6 gl-gpu

`build/gl-gpu [group|group/name ...]` runs the OpenGL driver `gl/` on the
card through the in-process core (docs/plans/opengl-plan.md G1): the
conformance scenes of `gl/tests/scenes.c` (the same file G2's `gltest`
runs in the guest), each a small picture read back with glReadPixels and
compared with a model of GL's rules the scene computes (pixel centres,
window row 0 the lowest, the provoking vertex, facing, the fill rule,
colour quantisation). Groups: `basic` (since G10 first `fresh`: a new
drawable's contents before any clear, colour 0, depth 1, stencil 0, and
a `GL_LEQUAL` quad at window depth 0 on it, judged only as the first
scene on its drawable; clears, viewport, scissor,
points, lines, the polygon primitives, smooth and flat shading, culling,
pixel centres, the fill rule, dither, errors), `xform` (ortho, frustum,
transforms, the stacks, depth range, clipping, an 8192 viewport,
polygon offset), `raster` (alpha, blending, depth, colour mask, stencil,
polygon mode), `read` (formats, types, alignments, clipping), `tex`
(step G5: `formats` 24 internal and client format pairs, `env` the four
GL 1.1 modes on six base formats, `filter`, `mipmap` every
minification filter at levels of detail -1 to 7.25, `wrap` REPEAT and
CLAMP with GL_CLAMP's edges under LINEAR, `subimage`, `names`,
`incomplete`, `respec`, `max-size` 4096 x 4096; the model samples by GL
1.1 3.8 with the card's 1/256 filter weights); no argument runs all of
them in three configurations (64x48 and 67x53 BGRA8 with depth 24 /
stencil 8 asked, 67x53 B5G6R5 with depth 16), then `present` (the copy
out to a pitch-linear surface), then with `tex` (or none) `tex/wrap`
once more with the GL opened under `GL_OPT_CLAMP_SPEC` (gl32's
`GlClampSpec`: the border colour blended in at GL_CLAMP's edges). Lines are
`gl-gpu: ok   <scene> <what> (<config>): ...`, `gl-gpu: FAIL ...` with
the first three wrong pixels (`x,y=got/want` RGBA) and a map of the
lowest rows, `gl-gpu: info ...`, gl/'s own `gl: ...` log; the last line
`gl-gpu: done: N failure(s) of M checks`. First clean run on card B:
2026-11-15, 327 checks, 0 failures, 4.3 s; with `tex` (G5, 2026-11-15)
395 checks, 0 failures, 4.7 s; with `swap` (G7, 2026-11-16: `swap/interval`,
WGL_EXT_swap_control's name, functions and interval) 410; with G8's
seven groups (2026-11-16) 536, 0 failures.

G8's groups (written 2026-11-15; first run on card B 2026-11-16: 126
checks, 0 failures, twice): `arrays` (the six
polygon primitives from arrays by `glDrawArrays`, by byte, short and int
indices, by `glArrayElement` and by `glDrawRangeElements`; 24 vertex and
colour formats; six interleaved formats; arrays that are off; coordinate
arrays), `cva` (two passes unlocked and locked, Quake III's colours
enabled after the lock, a repointed locked array, indices past the lock,
errors), `mtex` (`GL_MAX_TEXTURE_UNITS_ARB`, 4 x 4 modes on two units,
unit 1 alone, each unit's coordinate array, per-unit state), `envadd`,
`clip` (six planes, planes under rotations, a plane through depth),
`stencil` (Quake III's shadow volumes, clears, masks), `bgra` (texels and
read-back). gl-gpu opens the GL with `GL_OPT_EXT_TEST`, so the pending
rows' entries and enums work (rule 1); a scene whose entry is missing says
FAIL. Their models pass on the host's Mesa (2.7). Since their caps rows
are in (2026-11-16) they run the same without the option.

G9's scenes (2026-11-16; first run on card B: `gl-gpu read lists` 68
checks and `compat mtex lists` 57, 0 failures; the whole `gl-gpu` 598):
`read/depth` (scissored
depth clears and drawn depths read as floats with the y flip, the seven
element types under four pack alignments against table 4.7, clipping, a
read inside a frame as Quake III's flares do, errors; the drawn depths'
largest distance from their plane is printed in units of 2^-24),
`read/stencil` (clears and stencil operations as bytes, the seven types,
clipping, Quake III's `r_measureOverdraw` count; without stencil bits
GL_INVALID_OPERATION), `lists/undefined` (`glCallList`, `glCallLists`,
`glIsList`, `glDeleteLists` of lists that are not defined, inside
`glBegin`/`glEnd` too, errors), `compat/unit-numbers` (not GL: Quake
III's `r_primitives 3` strip with unit numbers 0 and 1 as
`glMultiTexCoord2fARB` targets draws as with the enums; 2 stays
GL_INVALID_ENUM). No caps row: depth and stencil read-back and the list
calls are GL 1.1. Their models pass on the host's Mesa (`gl-ref read
lists compat`, 54 checks; `compat`'s target 2 a known difference: Mesa
masks the target and has eight units).

G10's groups (written 2026-11-16; first run on card B the same day:
`gl-gpu fog fogdist aniso` 102 checks in the four configurations, 0
failures at the first run and at a second; `make hw-test` with them,
`gl-gpu` 700 checks, with `basic/fresh` 711): `fog`
(`modes`: the three modes at six eye depths under a glOrtho whose clip z
is neither |z_eye| nor w; `depth`: the linear factor's clamps and EXP2
along the depth, per pixel; `across`: GL_EXP across the eye plane, |z|
of each pixel; `floor`: a floor under a frustum, GL_LINEAR and GL_EXP;
`units`: fog after GL_MODULATE on unit 0 and GL_ADD on unit 1; `alpha`:
alpha through the fog, a clamped fog colour, GL_FOG off; `state`),
`fogdist` (GL_NV_fog_distance: `state`; `radial`: EYE_RADIAL_NV
and EYE_PLANE_ABSOLUTE_NV on a plane at z -10 drawn in quads of 4 x 4
pixels; `plane`: GL_EYE_PLANE's signed z in front of the eye and across
the eye plane), `aniso` (GL_EXT_texture_filter_anisotropic:
`max`, caps.c's limit; `state`; `levels`: the level a 16:1, 4:1 and 4:4
footprint samples at anisotropy 1, 2, 4 and the largest, on a texture
whose seven levels are one colour each; `forced`: the driver's forced
level, judged only in the run that forces it). With `aniso` among the
arguments, or none, gl-gpu runs the group once more in a fourth
configuration, "64x48 bgra8 d24s8 aniso forced 16", whose `gl_os.aniso`
answers 16 and whose models take it (`gls.aniso_force`). The rows of
both extensions and the limit are in `caps.c` since 2026-11-16, so the
groups run the same without `GL_OPT_EXT_TEST`. `basic/fresh` (G10, the
same day) failed on card B before gl/ cleared new buffers: the quad at
window depth 0 on 5 of 3072 and 688 of 3551 pixels (stale VRAM in the
Z32_FLOAT buffer, docs/hw/3d.md).

G18's groups (written 2026-11-16; first run on card B the same day:
`gl-gpu combine combine4 lodbias` 105 checks and `gl-gpu texlod edge` 39
in the three configurations, 0 failures at the first run of each; `make
hw-test` with them, `gl-gpu` 855 checks): `combine`
(GL_EXT/ARB_texture_env_combine: `functions`, the six functions at every
pair of colour and alpha scales on one unit; `sources`, the four sources
through the four colour and two alpha operands as REPLACE's Arg0,
INTERPOLATE's Arg2 and ADD_SIGNED's Arg1 on unit 1; `units`, four
two-unit environments, Unreal Tournament's and Serious Sam's modulate at
twice among them, on six base format pairs; `fog`, linear fog after two
combining units; `state`; each picture also blended by its alpha, so
that alpha shows at 16 bpp), `combine4` (GL_NV_texture_env_combine4:
`add`, GL_ADD and GL_ADD_SIGNED of four arguments with GL_ZERO and the
other unit's texture as sources, Unreal Tournament's fog-map
environment; `state`), `lodbias` (GL_EXT_texture_lod_bias: `max`,
caps.c's limit and the chain's last and first level at the largest bias
either way; `levels`, the level a 2:1 and a 4:1 footprint samples under
ten biases; `units`, each unit's own bias on one texture; `state`),
`texlod` (GL_SGIS_texture_lod: `max-level`, a chain of levels 0 to 3
incomplete, complete under a maximum level of 3, 1 and 0; `base-level`,
the levels counted from level 2, a texture without levels 0 and 1;
`clamp`, the least and largest level of detail; `state`), `edge`
(`clamp`: GL_CLAMP_TO_EDGE on s, t and both, NEAREST and LINEAR). The
models are written from the extensions' text and pass on the host's Mesa
(`gl-ref`: 560 checks, 0 failures, 40 known differences, none in these
groups). The seven rows are in `caps.c` since 2026-11-16. The scenes'
check of `GL_EXTENSIONS` (`basic/errors`) allows 511 bytes since G18
(255 before).

G21's groups (written 2026-11-16 on the host; first run on card B the
same day inside `make hw-test`: `light` 30 checks, `material` 18,
`texgen` 15, `texmat` 18, `cube` 24 in the three configurations, 0
failures at the first run, `gl-gpu` 960 checks; with G22's two scenes
`light/rescale` and `cube/wrap-r` 981): `light` (`directional`: twelve normals under a
directional light, ambient and emission, one facing away; `point`: two
point lights with attenuation, per vertex; `spot`: cutoffs 30 and 60,
exponents 4 and 0, the triangles at the cones' edges not judged;
`specular`: the half vector under the infinite and the local viewer,
shininess 16; `normalize`: GL_NORMALIZE off and on under a scaling
modelview, N.L above 1; `eight`: eight lights at once and
GL_MAX_LIGHTS where reported; `arrays`: normals as floats and as bytes
through glDrawElements with the colour material; `position`: lights
given under a modelview stay in eye coordinates), `material`
(`colour`: GL_COLOR_MATERIAL's five modes; `emission`: no light;
`shininess`: 0, 1, 8, 128; `alpha`: the lit alpha blended; `track`: the
colour material keeping the last colour), `texgen` (`object`, `eye`
(planes given under one modelview, drawn under another), `q` (s/q, t/q
per pixel), `mixed` (s generated, t given), `sphere`), `texmat`
(`affine`, `projective`, `q` (glTexCoord4 with q), `stack`, `arrays`
(four components under a matrix)), `cube` (GL_ARB_texture_cube_map,
pending: `faces` (24 directions, each texel of each face), `normal`,
`reflection`, `precedence` (before GL_TEXTURE_2D), `incomplete` and
`incomplete-2d` (an incomplete cube map: the unit off), `max-size` (a
2048 cube map's corners and middles)). The light models are GL 1.1
2.13.1 per vertex in doubles, the triangles interpolated; the texture
models sample a 4 x 4 texture or a cube of 24 colours under
GL_REPLACE, not judging pixels within 0.05 texel of a texel's edge.
`light/rescale` (G22, `GL_EXT_rescale_normal`): four unit normals off
and on under a uniform scale of 2 (halved, then unit again) and under a
scale of (2, 0.5, 0.5), where the rescaled normal is neither the
transformed nor the normalised one; `cube/wrap-r` (G22):
`GL_TEXTURE_WRAP_R` set on a cube map, answered, a value that is no wrap
mode refused, the picture as without it. The four rows (`GL_MAX_LIGHTS`,
`GL_ARB_texture_cube_map`, `GL_MAX_CUBE_MAP_TEXTURE_SIZE_ARB`,
`GL_EXT_rescale_normal`) are in `caps.c` since 2026-11-16, each after
its scenes passed on the card (pending, under `GL_OPT_EXT_TEST`) and in
the guest on a build carrying it.

Three scenes of 2026-11-17, from the owner's findings in the games
(docs/compat.md): `basic/flat-clip` (GL_FLAT with a colour at every
vertex: the six polygon primitives enlarged 40 and 3000 times about the
drawable's middle, then a fan and a strip on a floor under glFrustum
with vertices behind the eye, and the fan once more in one colour; the
model clips at the near plane; the three frustum checks failed in the
guest on card B before the pixel programs took flat colour inputs: the
floor at 0.23 to 0.71 of its colour, 1096 of 3042 pixels),
`cva/respecify` (colours enabled and locked with the positions, drawn,
rewritten in the same memory and specified again with glColorPointer at
the same address, drawn again: the Quake III engine's fog pass; failed
before gl*Pointer dropped a locked copy, 960 pixels) and `tex/stream` (a
texture rewritten by glTexSubImage2D before each of 192 quads of one
frame, whole at 8 x 8 and by its first rows at 128 x 128, as Unreal
Tournament and Quake 2 stream their lightmaps: passed before and after).
All pass on the host's Mesa (`gl-ref` 692 checks, 42 known) and on card
B (`make hw-test`: gl-gpu 3116 checks, 0 failures).

G11 (forced FSAA, 2026-11-16): with no argument, or with `fsaa` among
the arguments, gl-gpu runs every group (or the named ones) once more in
six configurations, "64x48 bgra8 d24s8 fsaa forced Nx" and "67x53
b5g6r5 d16 fsaa forced Nx" for N = 2, 4, 8, before the `GlClampSpec`
run, `gl_os.fsaa` answering N; `build/gl-gpu fsaa:N [group ...]` runs
one level only. The models then cover each sample at core/msaa.h's
positions (`gls.ms`: triangles, rectangles, lines as GL 1.3's
multisample rectangles, clip planes, the fog floor; varyings at the
pixel's centre; a textured triangle's pixels whose samples reach past
an edge not judged) and compare each pixel with the mean of its
samples within the resolve's rounding. The group `fsaa`: `edges` (a
flat triangle on the 1/16 grid and a rectangle on pixel edges against
`nv50_ms_tri_cover`, the Direct3D scenes' model; every pixel the
samples cover in part, where the mix is told from both colours, must
be blended under a forced level and none at 1x), `blend` (the same at
alpha 1/2), `depth` (a quad's edge through column 20 and a sloped plane
read as floats: the mean of the samples, the plane's depth at the
centre within 1e-5), `stencil` (the centremost sample's index across
the edge). First run on card B the same day: `basic` and `fsaa` at 4x
failed in `basic/points` (the OGL point raster rule, docs/hw/3d.md;
gl/ sets the D3D rule on a multisampled drawable since) and
`basic/fill` (its outline judged per pixel; per sample since), then
every group at 2x, 4x and 8x 652 checks a level, 0 failures; the whole
`gl-gpu` 2954 checks in `make hw-test`, 0 failures (one forced level
of every group takes about 6 s).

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
`clamp_spec`). Checks about gl/ or the G92 rather than GL (gl/'s limits
and strings, its 8-bit storage of RGBA4/RGB5_A1/RGB5, its completeness
rule, the card's 1/256 filter weights, GL 2.0's sizes that are not powers
of two) print `gl-ref: known ...` with the reason and are not counted.
Without libEGL it prints `gl-ref: skipped`. 2026-11-15, Mesa 26.0.8: 348
checks, 0 failures, 34 known; every G8 scene passes (86 checks).
2026-11-16 with G10's groups (llvmpipe has both of their extensions,
anisotropy up to 16): 412 checks, 0 failures, 36 known; every G10 scene
passes but `fog/across`, known: Mesa 26.0 takes |z_eye| per vertex and
interpolates it (ref/mesa's 27.0-devel takes it per fragment, as gl/
does). `aniso/forced` judges nothing there (Mesa forces nothing).
With `basic/fresh` (2026-11-16) and G9's scenes: 464 checks, 0
failures, 40 known (`basic/fresh`'s depth: Mesa's new pbuffer reads
depth 0; GL leaves it undefined). With G21's groups (2026-11-16): 534
checks, with G18's merged 630, with G22's two scenes 644, 0 failures, 42
known: every G21 scene passes but
`cube/incomplete-2d`, known: Mesa takes the next enabled target with a
complete texture (`texstate.c` `update_ff_texture_state`), gl/ the
cube map, the first enabled one, which leaves the unit off when it is
incomplete. Every `light`/`material` scene that reads the viewer, the
diffuse clamp or the spot exponent fails there when the model takes
Direct3D's rules instead (checked once by hand).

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
  `end:`), `sehtest: done: 0 failure(s)`. **0 failures is the pass.**
- Subcommands are matched against the end of the command line (`ddtest
  vsync`, `d3dtest fog`, ...); nothing else on the line matters.
- The Direct3D and DirectDraw tests write nothing to disk.

### 3.2 The programs

| Program | What it checks | Arguments | Latest result on record |
| --- | --- | --- | --- |
| `ddtest` | nv50hal.dll's DirectDraw HAL: H0 primary (caps, Lock, GDI readback), H1 video-memory surfaces (8/16/32 bpp, a 64-surface leak check, a 16 MB surface), H2 every Blt case on the HAL against DirectDraw's emulation byte for byte (fills, overlapping copies, clip lists, source colour keys, stretches, system-to-video copies), H3 flip chains (the display start read from the VxD after every flip, flip rate with DDFLIP_WAIT, vertical-blank waits, GetScanLine), exclusive modes 640x480x8/16/32, reclaim of a killed child's surfaces, T3 flip rates under every vsync / frame-limit setting | none: everything; `desktop`: H0 + H1 in the current mode; `gdi16`: GDI's 16-bit readback calibration; `vsync`; `reclaim`; `flipat W H [BPP [BACKS [HOLD]]]`: the H3 flip checks in one exclusive mode with 1-5 back buffers (BPP 32, BACKS 1 by default), each back buffer's GPU fill read back through BAR1 and the display starts checked against the chain's layout (base + k x frame); HOLD seconds: then the chain's last buffer on the screen, top half red (GPU fill), bottom half green (CPU write), between `flipat: HOLD` lines; diagnostics: `rate`, `latch`/`latch2`/`latch3`, `band`, `look8`/`look16`/`look32`/`vlook8`, `pal`, `ddex1`, `flip3`, `fliptrace` | 273 lines, 0 failures (2026-11-14, the HAL with the fault frame, no FAULT line); 171 checks at the phase 3 gate |
| `d3dtest` | the DX7 Direct3D HAL: D1 targets and clears, D2 pre-transformed scenes against DX7's RGB software device (coverage exact, colours within tolerance; the fill rule exact), D3 textures (every format, filtering, address modes, mip selection, DXT1-5 with NVIDIA's DXT1 decode, TEXBLT), bump mapping, colour keying, table fog, ZBIAS, D4 transform and lighting against the runtime's software T&L, legacy DX5/DX6 interfaces, dither, anisotropy, forced FSAA | none: everything; `aniso`, `bump`, `ckey`, `fog`, `fsaa`, `legacy` (with dither), `dither`; `fs16` (a probe); `entries`: GetInfo, SetRenderTarget and the clears of the DX7, DX6, DX5 and DX3 interfaces, each clear read back (what reaches GetDriverState, Clear, Clear2, SetRenderTarget; beside `haltest fault arm`); `exitlive`: a DX7 device left alive at ExitProcess (DDHELP's ContextDestroyAll) | 296 lines, 0 failures; `legacy` 109 lines, 0 failures (2026-11-14, the HAL with the fault frame, no FAULT line); `entries` 8 checks, 0 failures, `exitlive` 2 (2026-11-17); 125 checks at the phase 5 gate |
| `d3d8test` | the DX8 path: caps and formats as an application sees them, user-memory / vertex-buffer / indexed draws, vertex declarations over streams, state blocks, blend ops, the colour write mask, DX8 filters, vs 1.1 and ps 1.1-1.4 scenes (shaders assembled at build time), user clip planes behind a vs (clip space), fog after a shader, anisotropy, FSAA (forced and explicit, MULTISAMPLEMASK), ZBIAS, limits (4096x4096 textures, MaxTextureRepeat), point sprites, Present rates, a full-screen device's exit (its last unpresented draws must not land on the repainted desktop) | none: everything; `fsaa`, `aniso`, `limits`, `present`, `exit` | 354 lines, 0 failures (2026-11-18, with the exit scene; 352 on 2026-11-15); `exit` 4 lines (24 of 24 points red on the HAL before 2026-11-18); `present` 21 lines, every interval measured; `fsaa` 144 lines, 0 failures (2026-11-14, the HAL with the fault frame, no FAULT line); 195 checks, 0 failures at the phase 6 gate |
| `gammatest` | the gamma ramp through GDI, IDirectDrawGammaControl and IDirect3DDevice8, each read back through the API and through the VxD (GAMMA_GET, GAMMA_LUT), held 3 s with a `HOLD` line for the capture card | none: all; `gdi`, `ddraw`, `d3d8`, `crash` (a child killed with a ramp set), `hold` (GDI's half ramp for 20 s) | 176 lines, 0 failures, 0 skips (2026-11-14, the HAL with the fault frame) |
| `haltest` | the HAL from several processes at once (stabilisation item 11, docs/plans/hal-lock-plan.md section 8): children of itself, all windowed, synchronised by named events; roles `dd` (fill, Blt, Lock and read back every pixel), `tex7` (DX7 mipmapped textures made, locked, released), `d3d8` (a textured quad per new texture, the centre read back), `sb8` (state blocks recorded interleaved with a partner), `kill`, `abandon`, `mix` (d3d8 and dd in one process); afterwards video memory and the VxD's BOs back where they were | `stress [s [roles]]` (default 60 s, dd,tex7,d3d8,d3d8), `sb`, `kill [n]`, `abandon [same]`, `set NAME N` (a DWORD of the HAL's registry key), `role ROLE ...` (one child); item 12 (docs/plans/seh-plan.md section 6): `fault ENTRY KIND [AFTER [COUNT [ROLE]]]` (a victim child armed with `SehTest` for its pid beside a bystander, then a dd pass and the leak check; the victim logs every HRESULT that is not S_OK), `fault arm ENTRY KIND [AFTER [COUNT [PID]]]` (the switches only; then any program), `fault all KIND`, `fault disarm` | 2026-11-14 with the HAL lock: `stress 300` 6.06 million lock acquisitions, 0 waits, dd and tex7 0 failures, the d3d8 children 0.4-0.6 % wrong pictures (handle entries taken by another process's DestroySurface, fixed the same day: `stress` three times and `stress 15 d3d8,tex7` four times 0 failures, 556 000 d3d8 draws; docs/ddi/runtime.md section 9); `sb` 20 rounds 0 failures; `abandon` and `abandon same` 0 failures; `kill 5` (LockHoldMs 2000) four deaths inside CreateSurfaceEx taken over at once, then DDRAW.DLL's clients wedged (the runtime's); details in docs/ddi/runtime.md sections 5 and 10 and docs/plans/hal-lock-plan.md section 11. Item 12, 2026-11-14: `fault` for entries 5, 8, 9, 10, 15 (d3d8 and tex7), 18, 19 and 25 (kinds 1, 3-7) 0 failures each, one FAULT line per fault, the lock given back; `fault 25 1 0 100` the context dead after 16 (docs/plans/seh-plan.md section 12) |
| `sehtest` | the HAL's structured-exception frame (`hal32/seh.h`, stabilisation item 12) in an ordinary process: kinds 1-5 caught and answered (read and write of 0x10, a call of 0xFF0, integer division by zero, `ud2`); EBX/ESI/EDI/EBP/ESP and fs:[0] after a fault as before; 100 000 faults in a loop (the time per fault); a second thread; a guard inside a guard; KERNEL32's own frames (`IsBadReadPtr`, `lstrlenA`); the unwind of a frame below ours and through ours from a frame above; the x87 state after a fault; a fault inside the log, answer and resume stages; the first bytes of KERNEL32's RtlUnwind | none: RtlUnwind and a jump (the HAL's way); `ctx`: the changed CONTEXT | 2026-11-14, both variants 0 failures: a fault 1.5 us (jump) / 1.0 us (context), a guarded call without one 6.7 ns; the access-violation record's two parameters are 0 and ffffffff whatever the access (docs/ddi/runtime.md section 10) |
| `gdibench` | nv50.drv's 2D path through GDI | none: timings with GPU drawing on, off, on; `check`: 27 cases drawn by the GPU and by the DIB engine, compared pixel for pixel (lines `gdicheck:`); `matrix`: the check in every mode of 8 bpp and up, switched live; `soak N`: N minutes of random drawing with the cursor visible, a check every minute, a mode switch every ten; `stats`; `trap`: a PGRAPH trap and its recovery time | phase 2 gate: `matrix` 15 modes, 0 pixels different; `soak 60` 2.9 million operations, 59 checks, 5 mode switches (2026-11-02) |
| `xmmtest` | SSE state across task switches: CPUID, CR4.OSFXSR, 4 threads each with its own XMM and MXCSR pattern over thousands of switches, an SSE2 integer instruction | none; exit code 0 = all good | ok with `-cpu pentium3,+sse2` (2026-11-09) |
| `inputtest` | what DirectInput 5 and the window messages receive of injected input | `[seconds] [/kbd ex\|nonex\|off] [/mouse ex\|nonex\|off] [/log FILE]` (default 30 s, `C:\INPUTTEST.LOG`) | nvinput.vxd's keys and mouse reach DirectInput, keybd_event's do not (2026-11-13) |
| `dispprobe` | where the display start lives in the VBE modes and how vertical blank looks (registers diffed around VBE 4F07, the line counter, port 3DA) | none; `write`, `enc`, `enc8`, `enc16`, `show`. The screen jumps by 64 and 128 lines for a moment | research tool of phase 3 H3 (2026-11-02) |
| `gldemo` | a visible GL program for the swap, modes, swap interval and gamma (steps G6, G7); checks four marks of its own picture on the screen once a second | `[WxH] [full[=WxHxBPP]] [interval=N] [gamma=G] [secs=N] [front] [at=X,Y] [always] [nap=N] [modes[=SECS]] [cycle=N]` | lines `gldemo: ok`/`FAIL`/`info`, `gldemo: done: N failure(s)`; through `tools/vm/glrun.sh gldemo ...` |
| `gltest` | the OpenGL ICD through the system's `OPENGL32.DLL` and GDI (phase 8 step G2, docs/plans/opengl-plan.md section 6): the scenes of `gl/tests/scenes.c` (`basic`, `xform`, `raster`, `read`, since G5 `tex`, since G8 `arrays`, `cva`, `mtex`, `envadd`, `clip`, `stencil`, `bgra`, since G9 `lists` and `compat` (what a game needs beyond GL) and `read`'s depth and stencil scenes, whose extension entries come from `wglGetProcAddress`, which gives only reported ones: the rows are in `caps.c` since 2026-11-16, and a later step's pending row is run on a build that carries it; since G10 `fog`, `fogdist` and `aniso` (their rows in `caps.c` since 2026-11-16), since G21 `light`, `material`, `texgen`, `texmat` and `cube` (their four rows reported since 2026-11-16), the aniso models taking the tab's anisotropy as `SETTINGS_GET` finds it, and `basic/fresh` first on each window) that `gl-gpu` runs on the card from Linux, each on three windows (64x48 and 67x53 on pixel format 1, depth 24 with stencil 8; 67x53 on format 3, depth 16; the desktop's colour format), read back with `glReadPixels` and compared with the scenes' own model; `pf`: the formats as GDI lists them (the driver's three first, neither generic flag; the 24 generic ones after), `ChoosePixelFormat`'s picks for the games' requests, a context on each format whose bits are the descriptor's, the raster scenes on format 2, what `wglGetProcAddress` and `wglShareLists` reach; `swap`: four coloured quarters, `SwapBuffers`, the window's pixels on the screen read through GDI; `share` (G5): `wglShareLists` of a fresh context, each context drawing the other's textures, a deletion in one seen in the other, a context with a texture name of its own refused; `crash`: two children that kill themselves inside a frame, the VxD's buffer objects and channels (`BO_STATS`) back to before; `generic`: no driver format and "GDI Generic" (for `GlOff` = 1 and 8 bpp); `aniso:forced` (G10): the tab's anisotropy set to 16, the `aniso` group judged with it, the settings put back; since G11 the group `fsaa` and the models taking the tab's `fsaa` as found, and `fsaa:forced` (or `fsaa:N`): the tab's FSAA set to 2, 4 and 8 in turn, the named groups (none: every group) on the three windows judged per sample, the settings put back | none: every scene group, `pf`, `swap`, `share`; a group or `group/name`; `pf`, `swap`, `share`, `crash`, `generic`, `aniso:forced`, `fsaa:forced`, `fsaa:N`; `bpp=N` first: the desktop at N bpp for the run (`ChangeDisplaySettings`, as a game does) | `basic xform raster read pf` 393 lines, 352 checks, 0 failures at 32 bpp; `bpp=16` 362 checks, 0 failures; none (after `ddtest`, as the third channel beside GDI's and DirectDraw's) 361 checks, 0 failures; `crash` 4 checks; `generic` with `GlOff` = 1 and with `bpp=8`: 0 failures (2026-11-15, the VM, card B); G5 (2026-11-15): `tex share` 76 checks, `bpp=16 tex share` 77, none 434 checks, `bpp=16` 435, 0 failures (with `GL_MAX_TEXTURE_SIZE` reported); G8 (2026-11-16, the six G8 rows reported): `arrays cva mtex envadd clip stencil bgra` 129 checks, `bpp=16` 130, none 715 checks, `bpp=16` 716, 0 failures; G9 (2026-11-16, with `read/depth`, `read/stencil`, `lists`, `compat`): `compat mtex lists` 60 checks, none 777 checks, `bpp=16` 778, 0 failures; G10 (2026-11-16, its three rows reported): `fog fogdist aniso` 96 checks, `bpp=16` 97, `aniso:forced` 31 and 32 (the tab's anisotropy put back), `basic/fresh` 14 and 15, none 881 checks, `bpp=16` 882, 0 failures; G18 (2026-11-16, its seven rows reported): `combine combine4 lodbias` 108 checks, `bpp=16` 109, `texlod edge` 42 and 43, none 1025 checks, `bpp=16` 1026, `aniso:forced` 31, 0 failures; G21 and G22 (2026-11-16, their four rows reported): `light material texgen texmat cube` 108 checks, `bpp=16` 109, none 1151 checks, `bpp=16` 1152, 0 failures; G11 (2026-11-16): `basic fsaa read` 276 checks at the tab's 1x, `fsaa:forced` (every group at 2x, 4x, 8x) 2959 checks, `bpp=16 fsaa:forced` 2960, `swap` with the tab at 4x (`nvset fsaa 4`) 167, none 1168 checks, `bpp=16` 1169, 0 failures, the settings put back |
| `glprobe` | what Windows 98's `OPENGL32.DLL` and GDI offer an OpenGL ICD (phase 8 step G0), changes nothing: `OPENGL32.DLL`'s and `GDI32.DLL`'s version resources and where the ICD loader's strings (`OpenGLdrivers`, the `Drv*` names, `wgl*PixelFormat`) sit in their bytes; `QUERYESCSUPPORT` for 0x1100-0x1102 with two of nv50.drv's escapes as controls; the `OpenGLdrivers` keys and SYSTEM.INI/WIN.INI sections; every pixel format GDI describes on a `CS_OWNDC` window and `ChoosePixelFormat` for two game requests; a context on the generic format with the four `glGetString` strings and `wglGetProcAddress` of extension entry points; `GetRandomRgn(SYSRGN)` with the window, client and DC origin beside it, half covered, a quarter covered, uncovered; the time of `GetClientRect`+`ClientToScreen`, `GetRandomRgn`+`GetRegionData` and `GET_INFO`. Lines also in `C:\GLPROBE.TXT`; `done: N failure(s)` counts calls that failed (`FAIL` lines), not answers such as "absent" | none | new, not run yet |
| `nvinfo` | loads nv50core.vxd from its own directory, GET_INFO, a few REG_PEEKs, unloads; output on the console and `NVINFO.TXT` | `/hold` keeps it loaded 60 s | for a guest without the installed driver: with the driver installed it loads a second copy |
| `vbetest` | `drv16/vbe.c`'s mode list from a Win16 app through DPMI; sets no mode | none; built only with `make -C tools/win98 vbetest` | 27 LFB modes, VBE 3.00 (2026-11-01) |
| `HELLO.EXE` (`make -C tools/win98 hello-test`) | the MinGW DLL recipe on Windows 98: the probe DLL, one with a TLS directory without callbacks, one with subsystem 5.0; writes `D:\HELLO.TXT` | none | answered (2026-11-01, toolchain.md open questions 1 and 5) |

Tools that are not tests: `nvlog` (the log ring into a file), `nvset` (the
driver's settings), `iniset` (one SYSTEM.INI key for a test boot); the
remote agent `nvagent` and its input VxD `nvinput.vxd` are in their own
repository (tools.md "Remote control").

**Test conditions.** The gate runs used a 1024x768x32 desktop. On a 16-bit
desktop GDI reads 5- and 6-bit channels back one step high; H0 calibrates
for that, and `ddtest desktop` and `ddtest gdi16` pass there (2026-11-10).
Flip and Present checks judge against the measured refresh, not 60 Hz (the
EIZO as primary runs 75 Hz, 2026-11-09). ddtest's and d3d8test's vsync
checks run under vsync "application" and frame limit off whatever the
settings were and put them back only at the end: a run cut short leaves
a setting stored (environment.md 5.16).

### 3.3 Running them in the VM

The short way, with the VM up at the desktop (scripts in `tools/vm/`,
output in `$OUT` = `tmp/vm`, docs/tools.md):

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
   `tools/remote/nvremote.py --host 127.0.0.1 --port 9898 run --wait
   --timeout 600 'D:\BENCH\D3DTEST.EXE'` with the VM started with
   `VM_AGENT_PORT=9898` (environment.md 5.17).
3. Read the result: `grep '^d3dtest:' "$DEBUGCON" | tail -1` for the count,
   `grep FAIL` for the failures. The HAL's and the driver's own lines
   (`nv50hal:`, `nv50drv:`) are interleaved there; the VxD's are in
   `$SERIAL`.
4. For pictures: `tools/vm/capshot.py` while a scene holds (gammatest's
   `HOLD` lines say when), or `tools/vm/fbdump.py` on the surface's
   logged address.

Keys for full-screen DirectInput programs go through QEMU's `sendkey`
(`vmctl.py keys`), an external USB keyboard and mouse on the
guest's USB bus (`VM_NETHID`, environment.md 5.13; verified with
DirectInput 2026-11-14), or nvagent with `--vxd` (nvinput.vxd); the
agent's default `keybd_event` path does not reach DirectInput. Killing a
full-screen DirectDraw program leaves the display on its last frame
(`nvremote kill` posts WM_CLOSE first and restores the desktop mode; a
plain terminate does not, and the next start of the game may hang);
quitting through the program's own menu is the clean way, `nvremote
poweroff` the way to cycle the VM then (2026-11-12).

The remote agent's own VM test plan (eight steps, nvinput.vxd's
conventions) is in the nvagent repository's `host/README.md`; it passed
in the VM on 2026-11-13 (its `nvinput/SOURCES.md`).

### 3.4 Fresh install: the kit on a clean guest

What a user does with the release kit, on a copy of the VM's disk, with
nothing of the dev loop (no DEVCOPY line, no transfer disk files, no
nvagent until the driver is in). The main image is not touched: the VM
must be off while the copy is made, and the copy runs in its own
`VM_DIR` (vm.conf), so its monitor socket, logs and disks are its own.

1. `make baremetal`. With the main VM shut down (Start > Shut Down,
   as `cycle.sh` does): `qemu-img convert -O raw -l
   snapshot.name=clean-install ~/win98/win98.qcow2 tmp/freshvm/c.raw`
   (`clean-install`: Windows 98 SE, DirectX 9.0c, VBEMP at 1024x768x32,
   no COM1 change, no boot menu; environment.md 5.5).
2. The kit onto C: as on the PC with the disk mounted on Linux: `mcopy -i
   c.raw@@1M -s -Q install/out/baremetal/NVLEGACY ::/`, the agent's
   key as `C:\NVAGENT.KEY` (inert until the agent is started) and, since
   the kit no longer carries the agent (2026-11-18), the nvagent
   repository's `build/nvagent/nvagent.exe` and `build/nvinput/nvinput.vxd`
   into `C:\NVA\`; then
   `qemu-img convert -O qcow2 c.raw tmp/freshvm/win98.qcow2`. An empty
   64 MB `transfer.img` (run-win98.sh attaches one; unpartitioned,
   Windows ignores it) and a link to `gts250.rom` complete the directory.
3. `VM_DIR=$PWD/tmp/freshvm VM_AGENT_PORT=9898 VM_NETHID=0 VM_SOUND=none
   tools/vm/run-win98.sh`; every `vmctl.py` call takes `--sock
   tmp/freshvm/mon.sock` (its default is the main VM's socket).
4. Until the agent runs, the screen comes from the card's VRAM:
   `fbdump.py --sock ... --phys E0000000 1024 768 4096 32` (BAR1 from
   `hmp "info pci"`; VBEMP's desktop is at its base, nv50's at +1 MiB).
   Clicks with `vmctl.py click` after `hmp "mouse_set 2"`; long moves
   sometimes stop short, so check each with a dump.
5. BAREMETAL.md section 4 word for word. Then the agent: Start > Run
   `C:\NVA\NVAGENT.EXE /install /allow 10.0.2.2` (the run below had it
   in the kit, `C:\NVLEGACY\NVAGENT.EXE`).
6. `nvremote run --wait` of `C:\NVLEGACY\BENCH\DDTEST.EXE`,
   `D3DTEST.EXE`, `D3D8TEST.EXE`, `GLTEST.EXE basic tex pf` (results in
   the copy's `debugcon.log`: LogTo is automatic and the VM's port 0xE9
   reads back), a mode change in Display Properties, the GeForce tab,
   `NVLOG /q`, a full restart, then section 8's way back to VGA and
   `REMOVE.REG`.

Run 2026-11-18 (kit of commit 28322a7, card B): the wizard asked nothing
beyond what section 4 says; the restart prompt comes only after both
Close buttons. The desktop came back at VBEMP's 1024x768x32 (not the
INF's 640x480), self-test ok. ddtest 273 lines, d3dtest 299, d3d8test
352, `gltest basic tex pf` 349 checks (the ICD from the INF's
`OpenGLDrivers` entry, format 1 the driver's), all 0 failures, no FAULT
line. 1920x1200 (the EIZO's native mode) offered and set through Display
Properties, kept after a full restart with POST; the GeForce tab opened
with the screen, the settings and the fan. Back to "Standard PCI Graphics
Adapter (VGA)": a 640x480x4 desktop on the VBIOS's VGA mode, the VxD not
loaded; left behind the five files in SYSTEM, `INF\OTHER\nvlegacyNV50.INF`
and the three registry entries `REMOVE.REG` deletes (checked with
`regedit /e`).

## 4. Applications

### 4.1 SDK samples

`tests/sdk/README.md` is the matrix of DirectX SDK samples per phase and
the results: the DX7.0a SDK DirectDraw samples (phase 3: DDEx1-5,
Donuts, Stretch, Wormhole, FSWindow; DDOverlay reports no overlays), all
27 DX7 SDK Direct3D samples and the five tutorials (phase 5; BumpEarth's
device rebuild and the Enumerate tutorial's T&L choice fail by the
programs' own bugs), and the 36 DX8.1 SDK Direct3D samples (30 on the HAL
at D7; with phase 6 all but VolumeTexture and RTPatch, which use volume
textures and patches, not advertised, and fall back to the reference
rasterizer). Binaries: the DX7.0a SDK from archive.org item `dx7adxf`
(`dx7adxf.exe`, MD5 e55086ddcef274fbfe47fc3199ae4386), the DX8.1 SDK from
`dx81sdk_full.exe` (MD5 28533018267fa278bb1c603a67d86d2f, media through
the `DX81SDK Samples Path` registry value); they reach the guest on CD
images (the DX7 SDK samples and the game installer of phase 3 are kept
as `$VM_DIR/downloads/dx7sdk/dx7samples.iso`). Full screen is a sample's
Alt-Enter (640x480x16), windowed the desktop.

### 4.2 Games

`tests/games.md` lists every title with its interface, what it needs, the
phase it became testable in and its status; what each game does and needs
is in `compat.md`. Games live on the games disk (E:), CD images go in
through `VM_CD` or `hmp change` (data tracks only). Per-game handling
learnt in the VM (options files, how to quit cleanly, which keys reach a
menu) is in games.md. Not possible without KernelEx (excluded): 3DMark05,
3DMark06.

What an OpenGL game asks for is read from its files on the host before it
runs (phase 8 G15): `python3 -I tools/linux/glstrings.py --aggregate
--archives DIR...` lists per game directory the OpenGL imports, the GL
entry points and extensions named in its executables and renderer DLLs,
the modules, pixel-format and driver hints and its GL settings in .ini and
.cfg files (read-only; installers that are zip files are read in memory).
The results are in compat.md, "OpenGL in the owner's games".

### 4.3 Benchmarks

**3DMark2000** v1.1 (the free edition from QuickInstall's extras): the
default benchmark, 1024x768x16, 16-bit textures and Z, triple buffering,
D3D hardware T&L, 20 tests. With vsync honoured (flags 0 make the HAL wait
for the vertical blank) every test runs at the 60 Hz refresh, so that
score says the benchmark runs, not how fast the card is: 4306 at the gate
(2026-11-03), 4318, 4319, 4320 with the fixes of 2026-11-06. With vsync
off: 20063 and 20318 (2026-11-09). Not run: the two Image Quality tests,
other depths and resolutions; its CPU test reports that it cannot run
(open).

**3DMark2001 SE**: the default benchmark, 1024x768x32, D3D hardware T&L,
17 tests, with `nvset vsync off` (with vsync "application" every game test
runs at the refresh: 6589 with the x87 HAL, useless for comparisons,
2026-11-09). The configuration of the comparisons of 2026-11-10: the EIZO
as primary at 60 Hz, the second screen off, the HAL's `Profile` registry
value on for its per-frame profile (hal32/README.md). Scores on record:

| Date | Build or setting | Score |
| --- | --- | --- |
| 2026-11-07 | D7 (DX8 path), vsync | 5345 (5277 while frames were read out) |
| 2026-11-07 | phase 6 gate, vsync, all 17 tests on the card | 6585 |
| 2026-11-09 | x87 HAL / SSE2 HAL, vsync off | 17697 / 17914 |
| 2026-11-09 | HAL CPU-time changes, vsync off | 17496 -> 19784 |
| 2026-11-09 | EIZO at 75 Hz as primary plus the capture card on head 1 | 20029 |
| 2026-11-10 | the owner's run, own configuration | 23284 |
| 2026-11-10 | noisy host (capview window, remote desktop) / quiet host | 21755 / 22969, 22961, 22979 |
| 2026-11-10 | forced 4x FSAA: uncompressed / colour compressed / colour and Z compressed | 9259 / 10338 / 12249 |
| 2026-11-14 | card B (second board, same boot clocks), HEAD 1121325, quiet host, capture card as the only screen | 23323 |
| 2026-11-14 | the HAL lock (item 11), the same conditions, three runs each way alternating, `LockOff` 0 / 1 in one boot | 23316, 23207, 23229 / 23266, 23229, 23290 (means 23251 / 23262: no cost to see; about 0.69 million acquisitions a run, 0 waits); in the same boot `ddtest rate` (8/16/32 bpp, two runs each way) 28447 / 28682 flips a second (a flip about 35 us; the spread within one setting 2.5 %), `d3d8test present` with vsync off 4416 / 4415 Presents a second |
| 2026-11-14 | the structured-exception frame (item 12), the same conditions, three runs each way alternating, `SehOff` 0 / 1 in one boot | 23278, 23263, 23294 / 23342, 23307, 23333 (means 23278 / 23327, -0.21 %); a fourth pair in the other order 23261 (off) / 23228 (on): lower with the frame in all four pairs, -0.19 % over them; the frame's own cost 4.2 ns an entry (`SehTest` kind 9); `ddtest rate` 27963 / 28065 flips a second, `d3d8test present` (vsync off) 4417.9 / 4417.7 Presents a second (docs/compat.md) |
| 2026-11-14 | the cross-process handle fix (1b3b657) with the lock on, the same conditions | 23325 (Car Chase 323.7/158.5, Dragothic 329.6/187.3, Lobby 334.8/188.3, Nature 138.0 fps; fill 3053/13610 MTexels/s; point sprites 37.4 MSprites/s): unchanged |
| 2026-11-18 | 3b9c302 / b827f7a, card B, quiet host, SHOT=fb, worktree builds deployed with `DEPLOY_OUT`, alternating; then 187d2be (the program-lookup memo) | 23280, 23279, 23291 / 23221, 23192, 23147, 23177 (means 23283 / 23184, -0.4 %, the high-detail game tests -1.0 to -1.4 %, no overlap); 187d2be 23381, 23370 (docs/compat.md) |

Point Sprites went from 12.0 to 35.8 MSprites/s with hardware point
sprites (2026-11-09; the owner's Radeon X800: 74.9).

**How to compare builds**: on a quiet host (no capview window: the capd
service keeps the capture stream open headless, docs/environment.md; no
remote desktop, nothing building; host load moves the game tests by 5-12
%, environment.md 5.19), back to back in one session, `nvset` checked
first; or, inside one boot, A/B with a temporary registry switch between
the two code paths (Motorhead's Z lock: 127 vs 142 fps in the same race,
2026-11-13). Record `top` during the game tests.

**OpenGL: what a frame costs** (docs/plans/gl-perf-plan.md GP0,
2026-11-16). nv50gl.dll logs five lines when a context ends: `context
drew` (array and glBegin draws, vertices in the draws' ranges, indices,
program changes, constant uploads), `context copied into the vertex
ring` (KiB copied raw at the client's stride, converted, for locked
arrays with the inputs drawn from a lock's earlier copy, immediate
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
timed part (the ICD's 512th swap, the HAL's first `flips: 600`; the
UT2003 fly-by lasts about 12 s, not its 77 s of game time), runs added
up to 1000 samples or more, `tools/win98/modlist` for the guest's
modules, an unstripped link of the same build for the names and
`objdump -d` of the hot addresses; the HAL's `Profile` 1 for Direct3D.
The scripts of GP0 and GP1 are in the gitignored `tmp/gp/`.

## 5. Golden images and references

There are no golden images yet: `tests/sdk/README.md` plans comparisons
against Windows XP with NVIDIA's driver on the same card
(`tests/golden/<sample>/<res>.png`, judged by `tools/capture/compare.py`
with a threshold), and neither the directory nor any capture from XP
exists. Phases 3 to 6 were judged by photos of the monitor, capture-card
frames and `fbdump.py` frames, by the owner's eyes at the gates, and,
pixel by pixel, by the test programs: d3dtest compares against DX7's RGB
software device and the runtime's software T&L, or against values
computed on the CPU where the RGB device is not exact. The DX7 reference
rasterizer is not installed (the SDK ships only its symbols, so
`enablerefrast.reg` finds nothing), and the DX7 runtime has no switch
that hands an application the RGB device in place of the HAL: a game
without a software renderer has no reference in the VM. The owner's
Radeon X800 Pro machine has served as a reference for 3DMark2001
(2026-11-09).

## 6. Reading the evidence

| Source | What is in it |
| --- | --- |
| `$SERIAL` (COM1) | nv50core.vxd's log: `[E]`, `[W]`, `[I]`, `[D]` lines; fence timeouts with the PFIFO/PGRAPH dump (rule 7); interrupts; mode sets; the fan (`therm:`) |
| `$DEBUGCON` (port 0xE9) | `nv50drv:` (nv50.drv's debug build), `nv50hal:` (the HAL), the test tools' lines, nvinput.vxd's pre-call lines; QEMU truncates it at each start |
| `C:\NVLOG.TXT` (`nvlog`) | the VxD's ring: its own lines with seconds since load, plus the others' when `LogTo` sends them there; the log on a PC |
| `C:\BOOTLOG.TXT` | every VxD and 16-bit driver load of a boot; `LoadFail` lines for a refused driver (environment.md 5.9) |
| `C:\NVAGENT.LOG` | the agent's requests and nvinput.vxd's post-call lines |
| capshot / camshot / fbdump PNGs | the picture: scaled and compressed (capture card), photographed (webcam), or exact from VRAM (fbdump) |
| the QEMU monitor | registers, guest memory, BAR0 of a running guest (environment.md 5.15) |

Things that hide evidence: the HAL logs within a budget (in a long
session its texture lines stop, and the flip statistics are capped at six
lines a chain); a game's own log may be cut short
unflushed (Deus Ex's at 4096 bytes); `vmget.sh` reads stale data for files
written in the current boot; the capture card's first second is its
no-signal picture. A hang with the guest CPU idle in HLT and no
fence-timeout line is not a HAL wait: every HAL wait spins with a 2 s
timeout and logs, client fence waits are capped at 10 s, so such a hang
waits elsewhere (USER/Win16 lock, audio, the application).

Findings go into the topic documents (`docs/hw/`, `docs/ddi/`,
`compat.md`) with the date and how they were verified; the raw evidence
stays outside the repository (environment.md 5.20).

## 7. Bare metal

The driver has run on the i3 540 PC since 2026-11-15 (card A there since
2026-11-14). The kit (`make baremetal`, `install/BAREMETAL.md`)
ships `DDTEST`, `D3DTEST`, `D3D8TEST`, `GLTEST`, `GDIBENCH`, `DISPPROBE`,
`XMMTEST`, `GLPROBE` and `REGPEEK` in `BENCH\`; on a PC their lines go into the VxD's ring
and `NVLOG` collects them with the driver's. Driving the PC from the host
goes through `nvagent`/`nvremote` over the LAN (the nvagent repository,
installed on the i3 in `C:\NVAGENT`) (shots see only what GDI
sees, so full-screen tests need the capture card or a camera); the
null-modem log cable is untried. What is most likely to differ on real
hardware is listed in BAREMETAL.md section 10 and environment.md
section 6.
