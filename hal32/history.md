# nv50hal.dll: history

How the DirectDraw and Direct3D HAL was built, in the order it happened,
with the decisions taken on the way and the ideas that were overturned.
The current design is in `design.md` and the folder's overview in
`README.md`; this file is the record behind them, for whoever wants to
know why something is the way it is or finds an old step id ("H3",
"D1") in a comment or a log. The project-wide timeline is
`docs/history.md`, the gate log `docs/history/gates-2026-12.md`, the dated hardware
evidence `docs/history/hardware-2026-12-13.md`; the executed plans are archived under
`docs/history/plans/`.

## Step ids and where they landed

Code comments and old logs name the steps of the phases. Each step's
design lives in `design.md` now:

| Step | What | `design.md` |
| --- | --- | --- |
| H0 | the hand-off with nv50.drv, DriverInit, DDHALINFO | 2. The hand-off with nv50.drv |
| H1 | surfaces in video memory, Lock, GetAvailDriverMemory | 5. Surfaces and video memory |
| H2 | the DirectDraw channel, Blt on the 2D engine, GDI ordering | 6. The DirectDraw channel and Blt |
| H3 | Flip, vertical blank, scan line; later vsync and the frame limit | 7. Flips, vertical blank, vsync and the frame limit |
| H4 | palettes | 8. Palettes |
| H5 | the phase 3 exit (SDK samples, a game) | (this file) |
| D0 | Direct3D discovery: DDHALINFO's D3D part, GetDriverInfo, contexts, the DP2 walk | 10. Direct3D: discovery and contexts; 16. DrawPrimitives2 and the draw path |
| D1 | the 3D engine on the DirectDraw channel, render-target shadows, Z buffers, clears | 12, 13, 14 |
| D2 | pre-transformed draws, the vertex ring, pixel centres, the compiler linked in (`crt.c`) | 16; 1 (No C runtime) |
| D3 | textures | 18. Textures |
| D4 | transform and lighting, clip planes | 19. Transform and lighting |
| D5, D6 | the DX7 SDK samples, 3DMark2000, the phase 5 gate | (this file) |
| D7 | the DX8 runtime path: GetDriverInfo2, caps8, declarations, streams, handles, state blocks | 11, 17, 20, 21 |
| P0-P7 | phase 6: shaders (`docs/history/plans/phase6-plan.md`) | 22. Application shaders and the program cache; 23. Points |
| T3, T9, T10 | the driver tab's vsync and frame limit, anisotropy, FSAA (`docs/history/plans/drivertab-plan.md`) | 7; 18; 15 |
| F0-F8, C0-C6 | FSAA and its compression (`docs/history/plans/fsaa-plan.md`, `fsaa-compression-plan.md`) | 15. Multisampling |
| item 11 | the HAL lock (`docs/history/plans/hal-lock-plan.md`) | 3. The HAL lock; 21 (the arena) |
| item 12 | crash protection (`docs/history/plans/seh-plan.md`) | 4. Crash protection |
| G3 | the texture layout and TIC/TSC words shared with OpenGL | 18 |

## Phase 3: DirectDraw (2026-11-02)

The plan: steps in order, each done when its check passed on the card
and the result was in the gate log.

| Step | What | Done when |
| --- | --- | --- |
| H0 | Hand-off. nv50.drv answers `DCICOMMAND` (`ddhandoff9x.h`): DDVERSIONINFO, DDNEWCALLBACKFNS (keeps DDRAW16's `SetInfo`), DDGET32BITDRIVERNAME (`NV50HAL.DLL`, `DriverInit`, the shared block's flat address), DDCREATEDRIVEROBJECT (current mode into the block, `SetInfo`). nv50hal.dll (MinGW recipe, docs/toolchain.md): `DriverInit` fills DDHALINFO, caps and callback tables inside the shared block, with 16:16 pointers made from the block's selector; nothing accelerated yet | a test program (`tools/win98/ddtest`) gets a DirectDraw object with our caps, locks the primary, writes pixels, reads them back with GDI |
| H1 | Surfaces in video memory: CreateSurface/DestroySurface with `BO_ALLOC` (CPU pointer through BAR1, GPU address kept), Lock/Unlock waiting for the surface's last GPU use | ddtest creates, locks, fills and reads back offscreen video-memory surfaces at 8/16/32 bpp |
| H2 | Blt on the GPU: the HAL's own channel (`CHAN_CREATE` through DeviceIoControl), copies, fills, stretches, ROPs, source and destination colour keys (`NV50_2D COLOR_KEY_*`, a DESIGN open question), GetBltStatus; ordering against the GDI channel on the primary | a `ddcheck` (like `gdibench check`) compares every Blt case with DirectDraw's own software emulation, pixel for pixel |
| H3 | Flip and vertical blank: `SCANOUT_BASE` (display start inside the VBE framebuffer allocation, as VBE 4F07 does), WaitForVerticalBlank/GetScanLine (VGA input status 0x3DA in the VBE phase), GetFlipStatus | DDEx1-DDEx3 flip without stalls; ddtest measures flips per second |
| H4 | 8-bit palettes: SetEntries through the VGA DAC (as nv50.drv's palette.c) | palette samples (DDEx2/DDEx3, Donuts at 8 bpp) show right colours |
| H5 | Phase 3 exit (docs/history/DESIGN-2026-11.md): the DX7 SDK DirectDraw samples of `tests/sdk/README.md` and one DirectDraw game | gate log, owner sign-off |

Progress, all on 2026-11-02: H0 done (sequence in `docs/ddi/runtime.md` section 2).
H1 done (ddtest, 26 checks). H2 done (ddtest, 143 checks: fills, copies,
source colour keys and stretches on the GPU against DirectDraw's
emulation). H3: flips, vertical blank and scan line work (ddtest, 167
checks); its SDK check waited for the DX7 SDK samples. H4: palettes reach
the DAC, 0.45 ms per 256 entries (ddtest, 171 checks). H5 (samples):
DDEx1-DDEx5, Donuts, Stretch, Wormhole and FSWindow run right on the card
(photographed); DDOverlay reports no overlays and ModeTest lists the
modes. Three driver bugs were found and fixed on the way: the CR34
clobber, stale VxD handles and the flip take point. The DirectDraw game
came after (`tests/games.md`).

Notes from the steps:

- H0 used vmdisp9x's dddrv.c and vmhal9x's vmhal9x.c/ddraw.c as the
  reference for the sequence; nothing was copied (the owner's decision of
  2026-11-01 for the 16-bit headers applied to the hand-off code too).
- H1 allocated surfaces in the driver as docs/history/DESIGN-2026-11.md said,
  not carved by the runtime from heaps in `vmiData` (vmhal9x's way). At first
  the primary and everything H1 did not place yet (flip chains, overlays,
  textures, Z buffers, execute buffers) stayed with the runtime.
- H2 followed the nv50hal.dll section of docs/history/DESIGN-2026-11.md ("its
  own channel") over the CHAN_CREATE row of its ioctl table ("one [channel]
  shared by GDI and DirectDraw"); the row was left for the owner to reconcile.
  Destination colour keys and ROPs were not done on the GPU: ddcheck
  showed them correct in the emulation, and they stay there.
- H3: until H5 the take point was assumed at the line wrap, which let
  Donuts drop frames (63 frames a second at 60 Hz, flips written in the
  last 33 visible lines counted done a frame early); measured with webcam
  video, the display takes a new start when the line counter reaches the
  picture's height. Native modesetting (EVO) later replaced the CRTC
  write as the default path.
- H4: the HAL was given no palette callbacks once the runtime was seen to
  call none of them.

## Phase 5: Direct3D, fixed function (2026-11-03 to 2026-11-07)

Gate (docs/history/DESIGN-2026-11.md): the DX7 SDK Direct3D Immediate Mode
samples and 3DMark2000 run on the card.

| Step | What | Done when |
| --- | --- | --- |
| D0 | Discovery: a Direct3D HAL device appears at DX7 level. DDHALINFO's D3D fields, GetDriverInfo (D3DCallbacks2/3, extended caps, Z formats, Miscellaneous2 callbacks, GetDriverInfo2 minimal), ContextCreate/Destroy, a DrawPrimitives2 that logs every token and draws nothing | a DX7 sample creates a HAL device; the logged call sequence answers the open DDI questions it can |
| D1 | 3D on the card from the HAL: the method sequences of `shader/tests/gpu/gpu3d.c` moved into `pushbuf/` and shared; a channel per context; render targets block-linear (a linear colour target with Z is refused by the G92, 2026-11-03) as shadows of DirectDraw's surfaces, copied to the linear surface on Flip, Blt and Lock; Z buffers (D16, D24S8); Clear2 and DP2 CLEAR | a test program clears colour and Z and reads both back through Lock |
| D2 | Pre-transformed draws: DP2 primitives (lists, strips, fans, indexed), vertex data into a ring, vertex fetch, viewport and D3D pixel centres, pass-through vertex program, fixed-function pixel program for diffuse/specular; depth, cull, blend, alpha test, shade and fill render states | a test program draws known scenes on the HAL device and on the reference rasterizer and compares them |
| D3 | Textures: CreateSurface for textures (block-linear with a staging copy for Lock), CreateSurfaceEx handles, TEXBLT, TIC/TSC from the texture stage states, 16/32-bit RGB and DXT1-5, the fixed-function pixel pipeline | the test program's texture cases against the reference rasterizer |
| D4 | Transform and lighting: untransformed vertices, SETTRANSFORM, lights, material, fog, clip planes through the fixed-function vertex programs | the test program's T&L cases against the reference rasterizer |
| D5 | The DX7 SDK Direct3D samples (`tests/sdk/README.md`) | each runs right, photographed |
| D6 | 3DMark2000; then the phase 5 gate | gate log, owner sign-off |
| D7 | The DX8/DX9 runtime path with the same fixed function: GetDriverInfo2 caps (D3DCAPS8/9 without shaders), the DX8 format list, the DX8/DX9 DP2 tokens | DX8.1/DX9 SDK fixed-function samples |

The DX7 reference rasterizer turned out not to be installed (the SDK
ships only its symbols), so D2-D4 compared against the RGB device and
software T&L instead (`d3dtest`). Phase 5 was signed off on 2026-11-07.

Notes from the steps:

- **D0** (2026-11-03): D3D went into `d3d/` of the same shared DLL;
  contexts and surface handles became global tables. No hardware T&L
  until D4 (the runtime transformed and lit in software) and no
  GetDriverInfo2 until D7, so only DX7 caps were asked for. Textures, Z
  buffers and offscreen 3D targets were pitch-linear buffer objects in D0,
  and 3D flip chains used the VBE-window chain of H3. The DP2 walk only
  logged (debugcon, a budget of 400 lines, first sightings of each token,
  render state and stage state).
- **D1** (2026-11-03): the 3D object went onto the DirectDraw channel, not
  a channel per context as docs/history/DESIGN-2026-11.md's ioctl table said
  (the CHAN_CREATE row was left for the owner to reconcile). D1's plan had Z
  buffers as D16 and D24S8; they became Z32_FLOAT whatever the application
  asked (Mesa's Z16/Z24S8 kinds are bank-swizzled, which the core does not hand
  out).
- **D2** (2026-11-03): the shader compiler was linked into the DLL with
  `crt.c`. Until that day the gcc driver's `-lmsvcrt` supplied the memset
  and memcmp GCC emits on its own, and a second Direct3D process hung
  Windows in its first ContextCreate: since then the link uses
  `-nodefaultlibs` and `crt.c` has those functions. The vertex ring
  started at 4 MB of four segments; D3D's half pixel was first folded
  into the XYZRHW screen-to-clip offset and moved into the viewport
  translation in D4.
- **D3** (2026-11-03): textures stayed DirectDraw surfaces with a
  block-linear copy, instead of the plan's block-linear surface with a
  staging copy for Lock. Freeing a texture waits for the channel (no
  per-texture fence yet).
- **D4** (2026-11-03): the vertex ring grew to 16 MB (4 MB per call), as
  the runtime hands over whole vertex buffers with T&L. Vertex blending
  was left out (`wMaxVertexBlendMatrices` 0).
- **D7** (started 2026-11-07): a DX8-level driver (DDI 8, as vmhal9x)
  rather than DX9; D3DCAPS8 had no shader versions until phase 6 and
  `MaxPointSize` 1 (the runtime emulated sizes and sprites) until
  2026-11-09. On 2026-11-07: d3d8test 52 checks, 0 failures; 3DMark2001 SE
  completes (5345 3DMarks, the shader tests skipped as "not supported by
  hardware"); d3dtest still 125, 0. The same day: lights keyed by the
  application's index, mipmapped cube maps in every format, vertex
  declarations over up to 16 streams; state blocks, projected texture
  coordinates, short strides (d3d8test 121 checks, 0 failures); the DX8.1
  SDK samples. The DX8 runtime refused SKIP and non-FVF types for
  fixed-function use (d3d8test's probe), so the rest of the declaration
  parser waited for vertex shaders. State blocks were recorded one at a
  time across all processes until 2026-11-14.
- **D7 handle matching**: until 2026-11-14 DestroySurface matched an
  entry's local as well, and a DX7 process releasing textures took a D3D8
  process's handles with them (`haltest stress 15 d3d8,tex7`: 0.4 % of
  the draws), found by the HAL lock's stress test.

## Phase 6: shaders (2026-11-07 to 2026-11-09)

Scope: vs 1.1 and ps 1.1-1.4, the full DX8.1 feature level (the owner's
scope decision of 2026-11-07; sm 2/3 dropped). The plan
(`docs/history/plans/phase6-plan.md`) had steps P0 (compiler side:
`d3d_index` in the varyings, the ps fog epilogue, the fragment position
input for table fog, the vs clip-plane epilogue, fixtures), P1 (HAL
vertex shaders), P2 (HAL pixel shaders), P3 (state blocks and lifetime),
P4 (fog and depth on the card), P5 (targets: 3DMark2001 SE, the UT2003
demo), P6 (the DX9 interface check) and P7 (the gate). The gate passed
on 2026-11-07 with d3d8test 195 checks, 0 failures; the fog and clip
epilogues were confirmed by `make hw-test` on 2026-11-08.

- 2026-11-08: 3DMark2001's Advanced Pixel Shader water showed flashing
  blocks. Two fixes went in and stayed though neither changed the count:
  the constant buffers defined and bound once in `g3d_init` instead of
  re-emitting `CB_DEF_ADDRESS_HIGH/LOW`, `CB_DEF_SET` and
  `SET_PROGRAM_CB` before every `CB_ADDR`/`CB_DATA` upload (blocks of two
  or more quads in 110 frames: 22 before, 20 after), and the texture
  cache invalidation (18). The blocks were
  half-warps, and the cause was the backend placing texture register
  blocks anywhere; the fix (blocks on a multiple of 4) is in the backend,
  and PsDebug was made to bisect it (0x10 brings the old placement back).
  The 1-pixel horizon lines that stayed are 3DMark's own (closed
  2026-11-09: the owner's Radeon X800 Pro shows them too). A capture of
  every input of the water draw (PsDebug 0x100000, registry `CapDataMs`,
  the tool `gapcheck`) was built for the analysis and removed again.
- 2026-11-08: `PsDebug` and ADVAPI32 joined the imports.
- 2026-11-09: points (`MaxPointSize` 64, `D3DFVFCAPS_PSIZE`, sprites,
  the oPts clamp epilogue); d3d8test's `points:` scenes.
- 2026-11-15: d3d8test's clip-plane scenes with a vertex shader confirmed
  the planes in clip space in the VM (d3d8test 352 lines).

## The CPU-time changes of 2026-11-09

Seven changes cut the HAL's CPU time per frame: handle lookups through a
hash index, `REP OUTSB` log output, SSE2 index work, constants sent as
differences, constant rebuilds only when a constant reads the state,
vertex copies reused within a call, and Flip running one frame ahead under
latest wins. The same evening the lead bound (`FLIP_LEAD` 2) fixed the
stutter with vsync off: 3DMark2001's fill-rate tests had shown 4-8 new
display starts a second in GPU-bound scenes, because the CPU queued
hundreds of frames inside one refresh. Until 2026-11-10 each change could
be switched back with bits of the registry value `PerfOff`, to bisect a
regression in one VM run; the switches were removed once measured (the
changes together gave 3DMark2001 +13 %, and the lead bound fixed the
stutter at no score cost; the 3DMark2001 bisection, run 4, 2026-11-10).
The old behaviour is in git, in the commit before `p6: hal: drop the
PerfOff switches`. What each does and what to suspect it for is
`design.md` section 26.

Considered and not done, with the reasons in `design.md` section 27: a
VRAM copy per DX8 vertex and index buffer, a fence that does not drain
the GPU at every kick, a bigger pushbuffer.

## The driver tab's settings (2026-11-08 to 2026-11-10)

- **Vsync and the frame limit** (T3, 2026-11-08): `vsync` application /
  on / off and a frame limit `fps_div` 1..4 at fractions of the refresh;
  since 2026-11-10 the limit is `fps_max` (none, 15..200 fps in steps of
  5), counted in refreshes or by time; `fps_div` is retired and ignored.
  Before T3 flips always waited for the vertical blank (no
  DDFLIP_NOVSYNC), so 3DMark2000's numbers were all at 60 Hz.
- **DX8 presentation intervals**: Win98 SE's DX8.1 runtime reported
  PresentationIntervals ONE only although the caps offered IMMEDIATE and
  TWO..FOUR. On 2026-11-15 disassembly showed that d3d8.dll derives them
  from DDCAPS2_FLIPINTERVAL and FLIPNOVSYNC in D3DCAPS8.Caps2, which a
  DX8-level driver's GETD3DCAPS8 answer replaces; caps8 sets them since
  (d3d8test present: ONE 59.9, IMMEDIATE 4464, TWO 29.9, THREE 19.9, FOUR
  14.9 a second at 60 Hz).
- **Anisotropic filtering** (T9, 2026-11-09): `aniso` took `reserved[0]`
  of api.h's settings without a version bump.
- **FSAA** (T10): below.
- The 32 MiB scanout window of 2026-11-15 gave the native path 31 MB for
  flip chains; before it had 15 MB, and 1920x1080x32 and 1920x1200x32 got
  no chain at all. The GPU copies' budget followed the core's 16 MiB
  instance-memory cap the same day (701 -> 717 MB native, 686 -> 702 MB
  VBE).

## Legacy Direct3D and colour keying (2026-11-10)

The owner wanted DX5/DX6 games supported without costing performance.
Seen with Motorhead (interface 1): the runtime fills the DX7 ContextCreate
structure and uses CreateSurfaceEx handles for every interface (the "no
DirectDraw local before DX7" reading of the code that day was wrong), and
translated TEXTUREMAPBLEND MODULATE itself once.

- The DX5/DX6 texture render states were mapped to stage 0 the way Wine's
  ddraw does. The dwTextureBlendCaps and
  D3DPRASTERCAPS_DITHER had been dropped earlier that day for lack of a
  test (`p6: caps: drop DITHER and the legacy blend caps, test the texture
  limits`); they were offered again at the end of that work, the
  first offer (f8b2705) reverted in 497387f after the first VM run, and
  kept once `d3dtest legacy` and `d3dtest dither` passed. The dither's
  first VM run failed on the ROP's rounding (round to 8 bits then the top
  bits, not round(c n)); the second missed 30 of 2560 pixels just above
  8-bit half-way points; the dither now writes the middle of the step's
  8-bit bucket, and `d3dtest dither` passed 2560 of 2560 (2026-11-15).
- Colour keying in the pixel programs, with
  D3DPTEXTURECAPS_TRANSPARENCY in a commit of its own so it could be
  dropped alone; `d3dtest ckey` passed (35 lines, 0 failures).
- L6V5U5 bump maps through a CPU-converted X8L8V8U8 copy,
  the offer in a commit of its own.
- DX6-and-older lighting turned out to be the runtime's (closed
  2026-11-13): these interfaces have no hardware T&L.
- ZBIAS became a polygon offset on every interface on 2026-11-13 (it was
  logged and ignored before), with Wine's slope factor -n beside its
  units. On 2026-12-13 the factor went on every interface when
  Motorhead's shadow lay over its car, since one meaning for one render
  state looked cleaner. The same day the owner brought the factor back
  for DX7 and DX8 contexts, where the games had run four weeks with it,
  and kept factor 0 for pre-DX7 contexts only (design.md 14,
  `docs/history.md` 2026-12-13).
- A lower mip level or a cube face set on its own: the commit `p6: hal: a
  mip level or cube face as a texture: logged (or sampled)` sampled them
  through TIC views; that code could never run (no runtime hands one over)
  and went again in `p6: hal: a mip level or cube face on its own: the
  runtime binds none`.
- MULTIPLYTRANSFORM in a state block: the commit `p6: hal: state blocks
  record MultiplyTransform's product; ...` recorded it; the card showed
  D3D8 applies it at once, and `p6: hal: state blocks: MultiplyTransform
  executes, never recorded` followed.
- User-memory streams: until 2026-11-10 a short stride read up to
  vsize - stride bytes past the application's last vertex
  (`call_um_size` 0xFFFFFFFF); since then each draw reads exactly its
  vertices.
- The vertex ring, VRAM budgets and process reclaim: the same day
  `vid_used` became two budgets (`hal: a GPU-side VRAM budget for the
  HAL's own copies`, replacing `hal: count texture copies, ...`), BO_OWN
  handed a process its buffers (`vxd: hal: reclaim the BOs of a process
  that died without cleanup`), and `attached` became a list of pids.

## FSAA (2026-11-10 to 2026-11-13)

Planned in `docs/history/plans/fsaa-plan.md` (T10) as (b) forced FSAA from
the tab first, (a) the applications' DX8 multisample types second, one
machinery for both. F0 (the model `core/msaa.c`, the `fsaa` setting in
`reserved[0]`, no API bump), F1 (on the card: the sample table, Mesa's
resolve origin at phase 0 and the centre upload rule confirmed, 0 checks
failed), F2 (the HAL's multisampled shadows and Z companions), F3 (the
conformance scenes `d3d8test fsaa` and `d3dtest fsaa`), F4 (the tab; at
4x it showed "At 1024x768x32: 48 MB of video memory per game (of 240
MB)"), F5 (the format-list encoding: bit n - 1, probed with a registry
switch `FsaaProbe` that was removed after the measurement) and F6 (the
caps) were done on 2026-11-10. 3DMark2001 SE at 4x then scored 9259
against about 23000 at 1x: the fill tests were bound by the bus at the
boot memory clock. The compression plan
(`docs/history/plans/fsaa-compression-plan.md`, C0-C5, the same day)
gave the 4x/8x colour shadows and then the Z companions compressed kinds
(3.5x / 5x the fill rate). `D3DRS_MULTISAMPLEMASK`, logged and ignored at
first, was honoured from 2026-11-13. Not taken up: CSAA, alpha-to-coverage,
forcing on offscreen targets, one shared 8x intermediate.

## The Z lock (2026-11-12 to 2026-11-13)

Motorhead locks its 16-bit Z buffer every frame for its lens flares and
drew none while the lock was refused. The twin and staging buffer came
first, with the CPU converting one whole copy (the lock 10.4 ms at
1600x1200). Measured on 2026-11-12: the 2D engine refuses a converting
blit from R32_FLOAT, writes system memory at 60 MB/s, and CPU writes into
a VRAM twin through BAR1 are uncached (the race below 10 fps); detiling
with the 2D engine into VRAM first (7 GB/s) did not speed M2MF up. On
2026-11-13 the conversion went into 512 KB bands overlapped with the
copies (4.8 ms, the race 68 -> 127 fps, 1024x768 162 -> 256) and the
write-back to a row comparison (1.8 ms + a 7.5 MB copy -> 0.7 ms); the
same day the conversion moved onto the card, a pass into an R16_UNORM
target (`zpass.c`: 4.07 ms, 127 ->
142 fps, 1024x768 251 -> 275, back to back).

## The HAL lock (2026-11-14)

Stabilisation item 11, from two logs of 2026-11-07 ("DestroySurface
entered while DrawPrimitives2 is inside for 11 ms") that turned out to be
deaths, not races: 3DMark2001 had died inside DrawPrimitives2 (a log line
overflowing `wvsprintf`'s 256-byte buffer) and the other pid was the
cleanup; Motorhead's freeze of 2026-11-10 was DDHELP cleaning up after
Motorhead died inside ContextCreate. Before the lock, `hal_enter`
excluded nobody: it recorded `in_pid`/`in_what`, logged the overlap and
dropped a dead process's unkicked words (`hal_drop_dead_batch`), and
`hal.h` claimed DirectDraw serialised the calls while `runtime.md` said
nothing did; both were half right.

Steps (`docs/history/plans/hal-lock-plan.md` section 12): `lock.h` and
`test_lock` (782713a), `LockHoldMs` (1adf1a9), LockCensus moved before the
baseline (e894831), `haltest` and the unlocked baseline, which showed no
overlap at all (0796a3e), a fix for the 2D engine's cached source after a
fill found by `haltest mix` (f42c1fd: 296 of 300 wrong before, 0 after),
`procs[]` by compare-exchange (44dcac4), the lock itself (f4e4811),
`hal_recover` and `LockTest`/`LockTestPid` (c92eb74), state blocks per
context with `sb.h` and `test_sb`, which found the compaction loop on an
empty block (16c4c5a), the cost on record (97bf351), the documents. Gates
on the final HAL: ddtest 273 lines, d3dtest 296, d3dtest legacy 109,
d3d8test 341, d3d8test fsaa 144, gammatest 176, 0 failures each.
`haltest kill` showed the HAL's part right and the runtime wedging after
two to four kills (`docs/ddi/runtime.md` section 10).

## Crash protection (2026-11-14 to 2026-11-17)

Stabilisation item 12. Faults inside callbacks had hung Windows twice on
2026-11-03 (the msvcrt import and a stale surface local) and once on
2026-11-07; validating pointers was rejected (it cannot see those faults,
and costs a call per pointer on hot paths) for a frame of our own around
every entry. Steps (`docs/history/plans/seh-plan.md` section 14):
`seh.h` and `sehtest` (b6ba37c; the dispatch facts F1-F4 settled in the
VM), `test_seh` (6b82909), `guard.c` and `HAL_ENTRY` over the 25 entries
with the map file (c82a965), `SehTest` and `haltest fault`, the creations
freeing their surfaces after a fault (75b32a4), dead contexts, broken
recordings, DestroySurface's answer and the per-process key (73332de),
the remaining cases and an unprotected run that froze Windows as before
(b068eed), the cost (efa8280: -0.21 % in 3DMark2001 SE), the gates
(3a0b4a6). On 2026-11-15 a faulted DestroySurface of a chain member
started freeing the whole chain, and the log stage's fault kept its EIP.
On 2026-11-17 `d3dtest entries` and `exitlive` showed GetDriverState
reached by `IDirect3DDevice7::GetInfo(4)`, ContextDestroyAll from DDHELP
for a DX7 process that exits with its device alive, and Clear, Clear2 and
SetRenderTarget never called; ContextDestroyAll's fault answer started
freeing the pid's contexts (35bbb3b).

## Phase 8 and stabilisation (2026-11-15 to 2026-11-18)

- 2026-11-15 (phase 8 step G3): the texture layout, TIC and TSC words
  moved to `pushbuf/g3d_tex.c` for the OpenGL driver (0ef7c3f, 461179b);
  `test_texmap` recorded the old words first (64d3243). One log line
  changed: V16U16 textures are logged at creation with the other signed
  formats (the old test, TIC word 0 masked with 0x7f, never matched it).
- 2026-11-15: cube textures always CLAMP_TO_EDGE (acbcbb6; until then
  only the card tests clamped them); the DLL logs
  its attach and detach, which showed DDHELP as the only attach of a boot
  (bfb2de2).
- 2026-11-17: flat shading through flat pixel inputs instead of
  SHADE_MODEL FLAT (e33b71f), after Quake 2's water and Sega Bass
  Fishing's water strips showed the hardware's flat colour at c / w.
- 2026-11-18: `get_prog`'s memo of the program found last (d256cc8); the
  GDI check of a shadow of GDI's screen (64991c6), after the UT2003 demo's
  exit left its last draws on the desktop on the test PC.

## Transparency antialiasing (2026-12-01 to 2026-12-02)

Planned in `docs/history/plans/transparency-aa-plan.md` at the owner's
request: alpha to coverage on alpha-tested draws into a target with
samples, NVIDIA's "transparency multisampling" of the GeForce 7 era. TA0
put the switch into the settings' `flags` (bit 0, no API bump) and the
one decision `nv50_taa` into `core/msaa.c`, TA1 measured alpha to
coverage's masks on the card (`nv50_ms_a2c_mask`), and TA2 wrote the
decision into `emit_rs` beside the alpha test (2026-12-01). Two variants
were built behind the registry switch `TaaVariant`: keep (the alpha test
beside alpha to coverage) and replace (alpha to coverage instead of it).
From TA5's capture pairs the owner preferred replace and dropped 2x
(three coverage levels dithered over 2 x 2 pixels), and found the
dither inside partly transparent texels unwanted. TA5b added the
sharpened alpha, a remap in the pixel program before the coverage (a
constant width or one from the alpha's derivatives, the derivatives as
`quadop` in the backend). From TA5b's pairs the owner chose the
sharpened alpha with its width from the derivatives ("Sharpened by
slope looks best to me in all cases", 2026-12-02) as the only behaviour
of the tab's checkbox. Keep and the blending bit were removed, and
`TaaVariant` stays a registry-only switch for comparison and debugging.
TA6 measured the cost (`docs/software.md` "Transparency antialiasing").

## The 16-bit Z buffer (2026-12-17 to 2026-12-21)

Half-Life's Direct3D renderer showed its lightmaps in dashes on the
Z32_FLOAT buffer of a 16-bit request, its two passes a few ulps apart.
The first cure rounded each depth of a pre-DX7 context's draws in the
pixel program onto a grid of 2^-18, nearest for writes and painting
passes, down or up for test-only modulating passes (2026-12-18). It
cost the early depth test and per-sample depth, and a value written
through the Z lock missed the grid. The plan `docs/history/plans/z24.md`
then probed the card's 24-bit depth kinds of the untyped heap, built
the scaled 24-bit buffer behind the registry switch `Z16Mode` beside the
rounding, and compared the two in Uplink (`docs/history/plans/z24.md` section 5). The
24-bit buffer met every exit criterion: no more failed lightmap pixels,
the same hidden gate, `timerefresh` about 20 % higher, the lock and
depth fill scenes passed. It became the one design (design.md 14, "The
24-bit buffer"), and the rounding, its key field `ffps_key.depth16` and
`Z16Mode` went (2026-12-21).

## Decisions

| Date | Decision | Reason |
| --- | --- | --- |
| 2026-11-02 | DirectDraw gets its own channel, not GDI's | sharing needs nv50.drv's pushbuffer state in shared memory and a lock between 16-bit GDI code and 32-bit HAL threads |
| 2026-11-02 | A HAL blit touching the primary waits for GDI's fence and its own; offscreen blits stay asynchronous | an asynchronous primary needs a lock shared by nv50.drv and the HAL; left for when measurements ask for it |
| 2026-11-02 | Surfaces are buffer objects the driver allocates, not runtime heaps | docs/history/DESIGN-2026-11.md; the GPU address and fence per surface |
| 2026-11-02 | No palette callbacks; the DAC is loaded by nv50.drv through the VxD | the runtime calls none of them |
| 2026-11-03 | Direct3D in the same shared DLL | vmhal9x's second per-process DLL was not needed; contexts global |
| 2026-11-03 | The 3D object on the DirectDraw channel | one order for rendering, shadow copies, Blt and Flip without fences between channels |
| 2026-11-03 | Render targets drawn into block-linear shadows | the G92 refuses a linear colour target with Z |
| 2026-11-03 | No msvcrt: `crt.c` and `-nodefaultlibs` | msvcrt loads per process; a second D3D process hung Windows |
| 2026-11-07 | A DX8-level driver (DDI 8), not DX9 | the 9.0c runtime converts DX9 calls; scope ends at DX8.1 |
| 2026-11-07 | D3D ends at DX8.1: vs 1.1, ps 1.1-1.4 | the owner's scope decision; phase 7 (sm 2/3) dropped |
| 2026-11-10 | Z buffers stay Z32_FLOAT (with 8-bit stencil when asked), also for D16/D24 | the owner: more depth precision, less flicker in old games; the typed VRAM heap for Z16/Z24S8 kinds dropped |
| 2026-11-10 | Forced FSAA on flip-chain members only | render-to-texture targets stay exact |
| 2026-11-10 | Caps that need a VM run go in a commit of their own | so the commit can be dropped alone if the run fails |
| 2026-11-13 | D3DRS_WRAP0-7 not emulated | the G92 has no such interpolation, Wine does not do it; until a game needs it (the owner) |
| 2026-11-14 | One global recursive lock, owner word by compare-exchange, 3 s loud line, 10 s takeover | serialises deaths and the entries outside the runtime's locks; meets rule 7, costs 15 ns |
| 2026-11-14 | A structured-exception frame around every entry, no pointer validation | validation cannot see the faults on record and costs on hot paths |
| 2026-11-14 | Fault answers HANDLED with an error, never NOTHANDLED; the process never terminated | NOTHANDLED sends Blt and Lock to the emulation; TerminateProcess wedges DDRAW.DLL |
| 2026-11-14 | DDERR_GENERIC stays the answer for a faulted DrawPrimitives2 | a D3D8 device goes on after it |
| 2026-11-14 | The frame stays on (SehOff 0) by default | -0.2 % in 3DMark2001 SE, inside the spread between runs |
| 2026-12-01 | Transparency antialiasing decided per draw from the render states in `emit_rs`, the alpha test and `MULTISAMPLE_CTRL` written together | one write path, no state left on for a later draw (the plan's TR7) |
| 2026-12-02 | Transparency antialiasing replaces the alpha test with alpha to coverage of the alpha sharpened by its derivatives, at 4x and 8x only, with `TaaVariant` 2 and 3 kept for comparison and debugging | the owner's choice from the capture pairs; keep's code went with it |
| 2026-12-06 | The Direct3D device description offers 16-bit Z only (`dwDeviceZBufferBitDepth`), DirectDraw's depths and ZPixelFormats unchanged | the Shadows of the Empire demo took a 32-bit Z buffer and clears it through a Lock the HAL refuses for it, and every Z buffer is Z32_FLOAT inside, so the 16-bit twin's lock costs no precision. Extending the twin to 32 bits stays open |
| 2026-12-21 | A pre-DX7 context's 16-bit Z buffer is a scaled 24-bit buffer (kind 0x20, Z24_X8_UNORM, g = 4, a lean of 1/8 of a step), with no other design kept. A buffer the 24-bit format cannot take (an allocation refused, a DX7 or DX8 context's) is plain Z32_FLOAT | every exit criterion of `docs/history/plans/z24.md` held on both cards. Keeping the rounding for the buffers that stay Z32_FLOAT would keep a second design for cases that only a refused allocation reaches |

## Overturned

- **The DX9 DDI level and phase 7.** The README's first plan had the HAL
  at the DX9 DDI level, phases 3 to 7, with a `d3d/caps9.c` for D3DCAPS9
  and shader models 2 and 3, MRT, queries and instancing. Phase 7 was
  dropped on 2026-11-07; the HAL is a DX8-level driver and answers
  GETD3DCAPS9 with DDERR_CURRENTLYNOTAVAIL.
- **The x87-only link flags** (`-march=i686 -mno-sse -mfpmath=387`,
  direction 17's first form): the HAL is built for SSE2 and checks for it
  in DllMain.
- **A channel per Direct3D context** (D1's plan,
  docs/history/DESIGN-2026-11.md's CHAN_CREATE row): one DirectDraw channel
  carries all 3D work.
- **Z buffers as D16 and D24S8** (D1's plan): Z32_FLOAT always.
- **The take point at the line wrap** (H3 until H5).
- **The `PerfOff` switches** (2026-11-09 to 2026-11-10).
- **`FsaaProbe`** (2026-11-10, F5's probe).
- **The depth of a 16-bit Z buffer rounded in the pixel program**
  (2026-12-18 to 2026-12-21) and the switch `Z16Mode` that chose it:
  the scaled 24-bit buffer replaced it.
- **The PsDebug capture** (bit 0x100000 and `CapDataMs`, 2026-11-09):
  removed after the APS analysis.
- **Sampling a lower mip level or a cube face through TIC views**
  (2026-11-10): no runtime hands one over.
- **Recording MULTIPLYTRANSFORM's product in a state block** (2026-11-10).
- **One state-block recording at a time across all processes** (until
  2026-11-14).
- **`hal_drop_dead_batch` as the guard against a dead process's words**:
  it remains only under `LockOff`; the lock's takeover and `hal_recover`
  replaced it.
- **Matching a handle entry by the runtime's local** in DestroySurface
  (until 2026-11-14).
- **The 3D buffers freed at the last process's detach** as a regular
  event: only DDHELP attaches on Win98, so they stay for the session.
- **`fps_div`**, the frame limit at fractions of the refresh (retired
  2026-11-10 for `fps_max`).
- **SHADE_MODEL FLAT for flat shading** (until 2026-11-17).
- **MULTISAMPLEMASK ignored** (2026-11-10 to 2026-11-13).
- **Transparency antialiasing's "keep"** (the alpha test beside alpha to
  coverage) and `TaaVariant`'s bit 4 (also under blending that reads no
  source alpha), 2026-12-01 to 2026-12-02: the owner chose replace of
  the sharpened alpha.
- **VIEW_VOLUME_CLIP_CTRL 0x1080** (UNK7 | UNK12_UNK1, Mesa's value
  without NV50_SCISSORS_CLIPPING) for the draws and the Z lock's pass,
  until 2026-12-03: its x and y cut at the viewport's edges ran through
  the first row's and column's pixel centres under D3D's half pixel
  (design.md 15, "The screen's edges").
- **Clears bounded by the last draw's viewport** (`VIEWPORT_HORIZ(0)`
  left as `emit_viewport` wrote it), until 2026-12-03: a Clear in one
  viewport after draws in another cleared nothing (design.md 16,
  "Clears").
