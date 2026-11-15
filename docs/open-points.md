# Open points

Everything known to be open, by topic. An item names where its evidence
lives and what closes it. When an item is closed, the finding goes into
the knowledge base (`docs/hw/`, `docs/ddi/`, `docs/compat.md`,
`docs/environment.md`) and the item is deleted here; what was decided
goes into `docs/history.md` if it matters later. State of the branch
`p0-hw-bringup`, 2026-11-14.

The order of work is in `docs/roadmap.md`. Facts measured on the card
are in `docs/hw/`; runtime behaviour in `docs/ddi/`; applications in
`docs/compat.md`.

## 1. Decisions and actions for the owner

- **Game list** (`tests/games.md`, `docs/compat.md`): the DX6/7 and DX8
  titles beyond the ones run so far are still to choose. Far Cry 1.3x and
  early Half-Life 2 builds were candidates for the dropped phase 7 and are
  no longer needed.
- **Upstream bug reports to file** (`issues/`, gitignored): envytools rnndb
  CR0C/CR0D/CR35 and the G80 head raster position (ready); driverctl's
  files installed at `/` on Ubuntu (ready); Open Watcom 2
  `__segname("_TEXT")` dangling fixup in vmdisp9x's 16-bit drivers
  (ready); vesamini never finishing Windows shutdown on the G92 (draft:
  reproduce with an upstream Open Watcom 1.9 build first); QuickInstall's
  El Torito loader dividing by zero under SeaBIOS (ready).
- **Public release** (`docs/public-release.md`): the items marked "for
  the owner" there, in particular `core/tests/bios/gts250-scripts.txt`
  (swap for the synthetic ROM) and the `ref/` policy.
- **Live design doc**: the repository is the source of truth since
  2026-11-13 (`docs/DESIGN.md`); the live copy is a snapshot. Decide
  whether to keep refreshing it at milestones or to retire it
  (reasoning in `docs/DESIGN.md`, "Where this document lives").
- **Sega Bass Fishing, two scenes without a reference** (captures of
  2026-11-13, not in the repository): a white wedge under the boat on the
  left of the boat attract scene, and a seam in the underwater scene's
  water surface where one triangle's texture is at another scale. Possibly
  the game's own (no software renderer; the DX7 runtime offers no RGB
  device in place of the HAL). To judge against a GeForce-era capture or
  the Dreamcast original.
- **Deus Ex hang loading a saved game** (owner's sessions 2026-11-07 and
  2026-11-09): not reproduced headless on 2026-11-10 (4 loads of both
  saves, SB16 on). The game's thread blocks with the Win16 lock held; the
  trace's last HAL lines are the menu's flips, no level texture was ever
  created, and the `SwitchToBgnd` at the end of the trace is the owner's
  Ctrl+Alt+Del after the hang. Next: with the owner present, the same save,
  `UseSound=False` in DeusEx.ini, then with the host input detached
  (`tools/vm/vm-input.sh`).

## 2. Stabilisation (the current track)

In the agreed order (after this one, the remaining items of this file,
sections 2-7, before OpenGL; owner, 2026-11-14; item 12, crash
protection, done 2026-11-14, docs/plans/seh-plan.md):

1. **DOS boxes** (2026-11-14): the full-screen round trip works in the
   VM again (12 in a row; `docs/hw/display.md` "Release and DOS boxes")
   and the windowed box is not stale after it, without a mini-VDD. Left:
   - the same on the bare-metal PC (card A's VBIOS, a write-protected ROM
     shadow, no QEMU aids); whether the first re-take there needs the
     retry;
   - the mini-VDD functions (`docs/plans/modeset-plan.md` "DOS boxes on
     bare metal") are still unregistered: nothing seen needs them, the
     release comes after the VBIOS's takeover and that works. Whether a
     mini-VDD narrows the VDD's blank fill of the pages 0xB8-0xC7
     (`docs/ddi/runtime.md` section 13) is not known;
   - DOS programs in graphics modes (mode 13h, VBE) full screen and a
     DOS box started full screen by a PIF were not tried beyond the
     MS-DOS Prompt;
   - a native mode set that fails twice still ends dark: the VBE
     fallback's 4F02 answers 014F after the FULL release and the shutdown
     then hangs (`docs/hw/display.md` "Recovering a wedged engine").

Also in this track:

- **Fault answers not exercised** (item 12, docs/plans/seh-plan.md
  section 13 item 10): no program run calls Clear2, Clear, SetRenderTarget,
  GetDriverState or ContextDestroyAll (the runtimes send clears and
  targets as DrawPrimitives2 tokens; ContextDestroyAll is DDHELP's after
  a death), so their frames and answers were never driven by a fault;
  DriverInit's and DllMain's frames are covered by the gates passing with
  them, not by an injected fault. A DX5/DX6 game (Motorhead) or an
  application that calls `IDirect3DDevice::Clear` on the DX3 interface
  would reach Clear; `haltest fault arm 22 1` beside it.
- **A faulted DestroySurface of a flip-chain member leaves the chain**
  (item 12): its fault answer frees ordinary surfaces but not a chain;
  `blk->halFlipChain` and the chain's records stay until the next chain
  is created (`chain_free("left over")`). Nothing leaks (the chain is the
  VBE window's memory), but `surf_of`'s address lookup can match the old
  chain's front for a primary in the same mode meanwhile. Fix: free the
  chain in the fault answer as the body does (`surf_free` of a window
  record).
- **3DMark2001 SE 0.2 % lower with the fault frame** (item 12,
  docs/compat.md, 2026-11-14): four pairs of runs, both orders, the frame
  lower in each (-0.14 to -0.27 %); its measured cost (4.2 ns an entry,
  about a million entries a run) is a hundredth of that. Inside the 0.5 %
  criterion; what makes it is not known (stack depth, alignment, the
  extra call level of `hal_call`?). Settles with the HAL's profile on a
  pair of runs, or a variant of `hal_call` inlined into the wrappers.
- **A fault in a stage of the handler loses the first log line**
  (item 12, SehTest kind 7): when the log stage itself faults, only the
  second line (`FAULT in <entry>: answered ...; the log stage faulted`)
  is written; it carries no code or EIP. Rule 7 is kept (the fault is
  loud), the detail is not.
- **TerminateProcess inside DirectDraw wedges DDRAW.DLL's other
  clients** (runtime.md section 10, 2026-11-14): after two to four kills
  of a DX7 process inside CreateSurfaceEx, the next DX7 or DirectDraw
  process stops inside DirectDraw for good (the HAL sees no entry of it),
  while a D3D8 process goes on. The HAL's part is right (each death taken
  over at once); whether the runtime leaves its cross-process lock owned,
  and whether End Task of a hung game does the same, is open.
- **The census of games** (LockCensus, item 11 step 8): which entries a
  DX7 and a DX8 game of `tests/games.md` send without the Win16 lock
  (3DMark2001 SE's are in `docs/ddi/runtime.md` section 5), and
  GetFlipStatus, Clear, Clear2, SetRenderTarget, GetDriverState, which no
  run of 2026-11-14 called. The games need hands on the keyboard.

- **The log ring is too small for a real PC's test runs**: on bare metal
  the HAL's per-draw lines go into the VxD's 1 MB ring (in the VM they go
  to QEMU's debugcon), and d3dtest's draws wrap it within a second: 27 of
  its 296 result lines (the start of section D2) were overwritten before
  NVLOG read them, also with `NVLOG /follow` (2026-11-15; the done line's
  count, 0 failures, covers them). A larger ring, or the HAL's detail
  lines off unless asked for, would keep test logs whole.
- **The VBIOS handover logged as an error**: every switch of a DOS box to
  full screen logs "[E] disp: 1 interrupt with bits we do not handle:
  INTR_1 00000100 ... bit 8 is the VBIOS handover", which is the expected
  takeover; it belongs in an [I] line while the display is released.
- **Records of a process nobody cleans up after**: the HAL's SURFRECs,
  `vid_used`, contexts, state blocks and vertex declarations of a process
  that dies without ContextDestroy/ContextDestroyAll stay until the table
  or arena is full (the VxD reclaims the buffer objects since 2026-11-10;
  the HAL's own records are not reclaimed). Exact reclaim would need the
  clients' emitted fences in the core; the VxD's idle test holds twice
  2 ms apart because a channel switched out with methods in its saved
  cache looks idle.
- **Interrupts held off for long stretches**: `nv50_core_init`, run lists
  and channel drains hold interrupts off for up to 10-20 s on a failing
  channel; the fan timer cannot tick meanwhile (a starved tick leaves the
  duty where it was).
- **Silent hang on the first native mode set after Linux nv50tool
  sessions** (2026-11-09): the guest stopped after nv50.drv's DriverInit
  with no VxD log line (rule 7 violated); one `nv50tool disp-init` on
  Linux cleared it. Every display-engine wait in the VxD path needs a
  timeout that logs the PDISPLAY state, and the engine should recover
  (fini + re-init) instead of hanging.
- **GDI and DirectDraw channels** are ordered only by waits on each
  other's fences; a shared lock between nv50.drv and the HAL was left for
  when measurements ask for it.
- **CPU copies onto GDI's screen** (system-to-video SRCCOPY with a clip
  list) do not exclude the software cursor; untested with the cursor over
  the destination.
- **Bare-metal testing** started 2026-11-15: on the i3 540 PC (card A, its
  own Win98 SSD; kit `make baremetal`, `install/BAREMETAL.md`, driven
  through nvagent, docs/environment.md) the driver installs through the
  INF, comes up natively (VBIOS read from the card's PROM, the VBIOS
  handover, IRQ 10 shared through VPICD) and runs 3DMark2001 SE (20414,
  docs/compat.md) with a clean log. The VM gates pass there too
  (2026-11-15, through nvagent, results from the log ring with NVLOG):
  ddtest 273, d3dtest 0 failures, d3dtest legacy 109, d3d8test 341,
  d3d8test fsaa 144, gammatest 176 lines, 0 failures, no FAULT and no
  [E] line in any; five full-screen DOS box round trips with readable
  text, the desktop back each time, every MODE_SET 0 at the first try
  (no re-take retry), without the VM's aids (romguard, the iGPU's VGA
  memory). Not yet run there: games. Untried there: the log ring on a real PC, port 0xE9 reading back 0xE9 under
  QEMU's `-debugcon` (QEMU's `readback` default, from its source), whether
  the VxD loads and logs while Windows runs vga.drv, the real-mode REGEDIT
  import of `vgamode.reg`.

## 3. Direct3D and the HAL (`hal32/`)

### To confirm in the VM (written and unit-tested, not yet run there)

- **Dither and the legacy blend caps** (branch `legacy2`, last commit):
  dwTextureBlendCaps (DECAL, MODULATE, DECALALPHA, MODULATEALPHA, COPY,
  ADD) and D3DPRASTERCAPS_DITHER (also in the DX8 RasterCaps) are offered
  again, conditional on `d3dtest legacy` and every `d3dtest dither` check
  line passing (off: the ROP's rounding rule; on: the Bayer pattern and
  the 4x4 averages; X8R8G8B8 unchanged). The first offer (82123fd) was
  reverted (b4b0cc7) after the first VM run; the second run passed all but
  30 of 2560 dithered pixels, one step low where the value lay within
  0.017 above an 8-bit half-way point; the dither now writes the middle of
  the step's 8-bit bucket. Drop a value whose lines fail (rule 1).
- **Texture limits**: 4096x4096 textures and MaxTextureRepeat 8192 are
  tested by `d3d8test limits` (a 4096x4096 A8R8G8B8 texture sampled every
  64th texel and 1:1 at its far corner; WRAP on a 16x16 texture at texel
  indices 8128..8191 and -8192..-8129). If a `limits:` line fails, lower
  the cap to what passes.
- **Hardware point size and sprites** (MaxPointSize 64): d3d8test's
  `points:` lines and 3DMark2001's Point Sprites (12.0 to 35.8 MSprites/s)
  passed on 2026-11-09; still to see: PointSprites.exe with hardware VP.
- **Colour keying in Direct3D**: `d3dtest ckey` passed (35 lines, 0
  failures, 2026-11-10) and D3DPTEXTURECAPS_TRANSPARENCY is offered. Not
  done: COLORKEYBLENDENABLE (DX7, key texels blended as transparent black)
  is logged, no COLORKEYBLEND cap; keys on bump or DXT textures are
  ignored (logged).
- **Constant uploads against the draw before them**: the HAL binds its
  four constant buffers once and pushes only CB_ADDR/CB_DATA between
  draws. To confirm: d3d8test's scene "ps_1_4: 128 draws, c0 set before
  each" clean over several runs, and 3DMark2001's Advanced Pixel Shader
  with PsDebug 8 (c0 as the colour: one flat colour, no blocks). If c0
  still shows blocks, CB_DATA itself races: a ring of constant slots bound
  per upload (Mesa's UBO path, CODE_CB_FLUSH) or GRAPH_SERIALIZE before an
  upload.
- **The texture-register group rule**: APS with PsDebug 0 (no blocks
  expected) against 0x10 (the old placement, blocks expected) and 0x30 (old
  placement, a wait after every fetch: none expected). For `make hw-test`:
  a full-screen draw of two fetches in flight that share a group, the
  second from a large texture at scattered coordinates, counting pixels
  whose result holds the second fetch's coordinates.
- **Process cleanup lines**: after a D3D program is killed (Ctrl+Alt+Del,
  End Task) and DirectDraw unloads, the log has `nv50hal: DLL detach
  (pid ...): pid ... left without a detach` and the next D3D program logs
  `3D: context buffers at ...: ready` without `BO_ALLOC error`.

### Not implemented or not measured

- **Lines**: drawn with the hardware's (GL) rules; D3D's last pixel
  (LASTPIXEL) and row choice differ in 11 pixels of d3dtest's line scene
  (known gap).
- **Vertex blending**: `wMaxVertexBlendMatrices` is 0.
- **Not advertised**: range fog, edge antialiasing; D3DRENDERSTATE_ANTIALIAS
  is ignored (EnvCube asks for SORTINDEPENDENT on its cube faces).
- **DX8 presentation intervals**: Win98 SE's DX8.1 runtime reports
  PresentationIntervals ONE only although D3DCAPS8 and DDCAPS2 offer
  IMMEDIATE and TWO..FOUR. Find what the runtime keys on (a D3DCAPS8
  field, the DX7 caps, a GUID query) before a DX8 game's own interval
  choice works; the tab's forced vsync and limit work regardless.
- **DX9 applications on the DX8-level device** (phase 6 plan P6): unknown
  token path; does a DX8-level driver get their 1.x shaders, is
  GETD3DCAPS9 needed, does the runtime strip `dcl` tokens from converted
  vs_1_1 code. Settle with a d3d9 test program and the HAL's token log.
  The DX9 SDK samples have not been run.
- **VRAM copies of the DX8 vertex and index buffers** (needs the D3DBuffer
  callbacks, `docs/ddi/open-questions.md`); the REF_CNT wait-for-idle at
  every kick (needs a measurement of the 3D QUERY_GET fence against 2D
  copies on the card).
- **Performance pass not done**: render-target shadows are copied to the
  linear surface on every Flip, Lock and Blt; DXT rows under 64 bytes and
  system-to-video blits go through the CPU.
- **The Z-buffer lock's remaining cost** (Motorhead at 1600x1200: lock
  4.07 ms, 142 fps, 280 with the lock refused): the wait for the frame's
  draws (about 2 ms), the pass (0.64 ms) and the copy (1.34 ms, M2MF's
  2.9 GB/s into system memory), serialised in PGRAPH. Below that only a
  VRAM twin read through BAR1 would go (suits Motorhead's 10-90 us locks,
  costs seconds to an application reading the whole buffer). The
  write-back's comparison (0.7 ms of CPU a frame) could move to the card
  (a pass comparing the twin with the R16 target); not tried.
- **Z compression at 1x and 2x** (kinds 0x40/0x41/0x60/0x61): measured
  1.4-2.1x faster at 1x with tags, not run for correctness; the HAL's 1x
  Z buffer is the application's CPU-mapped surface (Lock), so it would
  need a GPU-only Z with copies on Lock (a 16-bit Z already has a linear
  R16 twin). Z32_S8_X24 DOUBLE traps (ZETA_STORAGE_TYPE_MISMATCH).
- **FSAA follow-ups** (`docs/plans/fsaa-plan.md` §7): the 8x resolve keeps
  one 2w x h intermediate per shadow (two per double-buffered chain, 12 MB
  at 1024x768x32), not one shared; whether forcing should also cover an
  application's offscreen `DDSCAPS_3DDEVICE` target of the display's size
  (windowed games); a Z companion's contents across 1x/MS binds (undefined
  depth for a game that interleaves render-to-texture and the back buffer
  with one Z and no clear; accepted, logged once per surface); CSAA
  (`_VC_` modes, Z24_C8 / Z32_S8_C8: out of scope); alpha-to-coverage
  (`MULTISAMPLE_CTRL` bit 0) as a later tab checkbox; a setting change
  while a game runs takes effect at the next chain.
- **Shader resources under shader-heavy games**: the shader token arena
  (2 MB, 1024 entries) and the program cache (160 entries, 512 KB code per
  stage) under games that create hundreds of shaders (UT2003); shader
  tables are shared across processes and freed only at ContextDestroy.
- **Vertex attribute formats** UBYTE4 (USCALED) and D3DCOLOR as shader
  inputs: parsed, never fetched on the card for vertex shaders (settle with
  a d3d8test skinning-index scene).
- **Clip planes with a user vertex shader**: a ClipMirror-like scene with a
  VS on the card is still to test (the plane space and the epilogue exist).
- **Runtime behaviour once VertexShaderVersion != 0**: whether the runtime
  still refuses SKIP / non-FVF declaration types for fixed-function use.
- **UT2003 demo**: occasional frame drops (not measured); to recheck on
  hardware vertex shaders (the owner played it before the vertex-shader
  caps).
- **3DMark2000**: the Image Quality tests (0 of 2 in the default run), a
  run at 32 bpp or another resolution; the CPU test "cannot run" (exact
  message not read; the guest CPU has SSE and 98 SE enables it, so the
  cause is open). 3DMark2000's per-test numbers were read off photos.
- **3DMark2001 on a monitor**: watched by the owner through the capture
  card only; a run on a monitor once clone mode is in daily use.
- **MFCTex**: the preset texture-stage effects (combo box) were not driven.
- **Golden images**: comparisons against Windows XP with NVIDIA's driver
  were planned (`tests/sdk/README.md`); phases 3 to 6 were judged by
  photos, captures and the test programs against the RGB device or
  software T&L. The DX7 reference rasterizer is not installed (the SDK
  ships only its symbols). Wine's d3d8 visual tests cannot run on Win98 as
  they are; individual cases are ported into d3d8test.
- **Legacy Direct3D**: whether the runtime translates every
  TEXTUREMAPBLEND value and the filter and address states itself (both
  paths work; the HAL's `legacy:` log lines tell); the dither runs in the
  pixel program before blending (hardware dithers the blend's result), so
  a blended draw dithers its source only.
- **D3DRS_WRAP0-7** (cylindrical wrapping) and its DX5 form WRAPU/V are
  not emulated: the G92 has no such interpolation (D3D10 dropped it), Wine
  does not do it either; left until a game needs it (owner, 2026-11-13).
- **Cube-map address modes**: the card tests force CLAMP_TO_EDGE on cube
  textures (`docs/hw/3d.md`: the measured face-tie rule), but
  `hal32/d3d/texture.c` `sampler()` uses the application's address modes
  for cube maps too. Check whether a WRAP cube map renders wrong on the
  card and whether the HAL should clamp (found reading the code,
  2026-11-13).
- **BumpEarth** (SDK sample, not our bug): fails on any device rebuild;
  with L6V5U5 offered, whether the rebuild picks it and runs is to be seen.

## 4. Shader compiler (`shader/`)

- **One colour output only** in the NV50 backend (MRT was phase 7).
- **Table fog behind a programmable vertex shader** and fixed-function fog
  after ps < 3.0 pixel shaders: generated (FF.md §8); the fragment
  position input was confirmed on the card by `make hw-test` on 2026-11-08
  for the fixtures, but the card runner checks it only at w = 1
  (`shader/tests/gpu/gpu_stage.c`).
- **ps 1.x range**: 1.1 shaders get [-8, 8] when 1.4 is advertised,
  confirmed only through Wine's measurements of real hardware. Accepted.

## 5. GDI driver, DirectDraw and the VxD (`drv16/`, `vxd/`)

- **Overlays** are not offered (DDOverlay says "no overlays"; Mosquito not
  run). Can the NV50 overlay layer scale YUV for DirectDraw overlays?
- **Blit operations left to DirectDraw's emulation**: ROPs other than
  SRCCOPY, destination colour keys, key ranges, mirroring, keyed blits
  from surfaces with alpha. Correct, but on the CPU.
- **Gamma**: HIRES at 16 bpp (how the head widens R5G6B5 into the 257
  entries; the capture card shows it; `gammatest`'s "half" ramp must give
  128,128,128 for white at both depths and the bands must not differ
  between 16 and 32 bpp); a D3D8 Reset or a DirectDraw mode change in a
  running game drops the ramp until the game sets it again (the mode set's
  reset); the VBE path has no gamma. Whether the armed method mirror
  (0x610a24/0x610a2c/0x610c5c + head * 0x540, + 4 the armed copy) reads
  back as GAMMA_LUT assumes.
- **CPU drawing right after GPU drawing is slower for a while** (95-103 ms
  against 77 ms in gdibench); the MMU/TLB hypothesis is unverified.
- **Guest clocks run slow under load** in the VM (QPC/timeGetTime 3.8 %
  slow during Donuts; flip completion keeps a frame of margin for it): a
  VM property, but it affects any timing measured inside the guest.
- **VBE fallback path**: GetScanLine is wrong with a digital output (the
  VBIOS scales; the counter counts the panel's lines while the head's
  timing registers show a stale VGA timing), which nothing can convert; the
  VBE path cannot choose a scaling mode (the VBIOS stretches); no gamma.
- **Display Properties' refresh list**: the MODES refresh-list format for
  Display Properties on the native path, and flip pacing with the second
  screen on, both still to check in the VM.

## 6. GPU core and hardware questions (`core/`, `docs/hw/`)

- **Card B's fan tachometer** (GPIO 7, FAN_TACH) is not read:
  `core/therm.c` could report the fan's RPM on such boards. Card A has no
  tachometer GPIO.

- **Teardown drain stops at PFIFO**: methods still in CACHE1 and work
  PGRAPH is executing are left to the context-save kick; a client fence
  before destroy is the reliable wait.
- **0x32ec run-list "pending" bit**: bit 8 (nouveau) or rnndb's layout
  (bit 12); never seen set.
- **Does the card invalidate PFIFO's TLB on a channel switch?** nouveau
  never flushes VM engine 5; our extra flush is harmless.
- **Which VBE framebuffer size to keep identity-mapped** in BAR1 when the
  geometry is unknown (16 MiB default).
- **PBUS MMIO read faults** (0x1100 bit 3): the full set of addresses in
  nv50tool's dump ranges that raise one, and what `nv50tool dump` should
  do about them. Under nouveau only a rate-limited sample is visible, all
  in PFB 0x100000-0x100fff. Over VFIO nobody acks the interrupt, so read
  0x9084 after each register to get the full set; then decide whether the
  dump skips the holes or reads them and acks (0x1100 bit 3 is what nouveau
  writes, bus/nv50.c:68).
- **Where the VBE framebuffer lives**: every mode's PhysBasePtr is
  0xFB000000 = BAR3 + 16 MB, which aliased VRAM 0 in the VBIOS's state
  (vesamini drew through it). After `nv50_core_init` turns BAR3 into a VM
  over instance memory it should hit instmem + 16 MB, yet VBEMP's repaints
  after nvblit's init looked right. Check by reading BAR3 + 16 MB against
  BAR1 + 0 after init; decide whether BAR3's VM keeps a 16 MB alias of
  VRAM 0 or the instmem mapping moves. nv50.drv uses BAR1. A VBE mode set
  after init leaves 0x1700/0x1708/0x170c unchanged, so the VBIOS does not
  reprogram the BAR VMs on a mode set; whether it writes through
  0xFB000000 is unknown.
- **VGA DAC writes in direct-colour VBE modes**: answered for 8 bpp
  (palette through the DAC works); open for 16/32 bpp gamma. Moot on the
  native path.
- **NV50_2D colour key**: source keying matches DirectDraw (measured);
  destination keying is left to emulation.
- **Fan control**: trip-point VBIOS tables are not driven (left as the
  VBIOS set them); nouveau's hardware thermal alarms
  (0x20480/0x204c0/0x204c4/0x20414) are not programmed (no PBUS therm
  interrupt handler). Record the longest observed tick gap (`therm:` log
  timestamps).
- **EVO ctxdma access mode**: the display ctxdmas carry ACCESSRW
  READ_WRITE (flags0 0x0019003d) as nouveau's do; with USEVM (0x0011003d)
  the EVO refused the handle (SET_CONTEXT_DMA_NOTIFIER: ERROR 4
  INVALID_ARG code 84, 2026-11-08). What USEVM means to a display without a
  VM behind it, and whether PRIV_US matters the same way.
- **A core channel busy for good** (0x610200 bit 31 set, bits 1:0 off,
  0x8f0d0008) after a supervisor sequence run with stale state (2026-11-08):
  no stage-3 request, deactivation and re-init time out, acks latch in
  0x610030 (0x800002b0). Which register unsticks it short of a POST:
  nouveau's nv50_disp_core_init "unstick" bits 0x800000/0x600000 (its
  conditions did not match: state 0x0d0000), PMC_ENABLE bit 30 (PDISPLAY
  reset), or the VBIOS's display init script, in that order, each logged.
- **Display connector / EDID**: the analog monitor through a DVI-I-to-VGA
  adapter gets no EDID through nouveau ("DDC responded, but no EDID") while
  Windows reads it through the VBIOS (VBE/DDC): the analog and digital DDC
  handling on the DVI-I connector differs between the two.
- **Flips on the display side**: a GPU-side flip (nouveau's
  nv50_display_flip_next: an EVO base/sync channel per head acquiring a
  semaphore the render channel releases after the resolve) or the VxD
  writing the queued start from the vblank interrupt once its fence has
  passed (one start a refresh without a HAL call, but a frame of latency
  and an interrupt path the VxD does not have). Not needed while FLIP_LEAD
  pacing holds; vsync on does not stutter.
- **Boot clocks**: reported by `nv50tool clocks` / CLOCKS_GET; the perf
  table and PDAEMON registers were not decoded further (reclocking is out
  of scope).

## 7. Environment

- **The VM depends on two aids since 2026-11-14** (`docs/environment.md`
  5.7): the iGPU's VGA memory decode switched off at every VM start, and
  `romguard.py` restoring the video ROM shadow after the VDD's blank
  fill. The first is not retested after a host power-off (card A's
  dither pattern of 2026-11-06 was a cold-boot finding); the second
  wants the QEMU report filed (`issues/qemu-pam-readonly-kvm.md`, a
  draft: the source reading is not verified against QEMU's tree) and
  goes when QEMU honours the read-only PAM range under KVM. A proper
  root helper for the iGPU's Miscellaneous Output register would be
  simpler than the detour through the QEMU monitor (owner: a sudoers
  line).
- **The option ROM hang of 2026-11-14 16:53** (`docs/environment.md` 4.5)
  and the KVM "emulation failure at EIP 0xa0000" restarts are probably
  the iGPU's VGA memory decode too (the VBIOS keeps data at 0xA000
  during its POST); not seen since the decode is switched off, 6 starts.

- **SMB share for the guest**: QEMU's built-in `smb=` cannot enable SMB1,
  which Win98 needs and current Samba disables; the way is an smbd of our
  own with its own smb.conf (`server min protocol = NT1`, guest access)
  through `-netdev user,guestfwd=tcp:10.0.2.4:139-cmd:smbd ...`, plus the
  guest's network client and PCnet driver. Gain is modest (driver changes
  need a guest reboot; tools come by ISO); do it when file exchange needs
  it.
- **The guest's IDE disk runs in PIO mode**: installing 3DMark2000 wrote
  at about 1 MB a minute (`rep outsw` to port 0x1F0, QEMU mostly idle).
  Worth checking the IDE driver's DMA mode or another disk controller in
  `tools/vm/run-win98.sh`.
- **No offline snapshot since phase 2** (`nv50-d1` is the latest named
  one); the guest has the benchmarks on C: and the drivers through
  DEVCOPY. Take one with the VM off.
- **The null-modem link** for the bare-metal PC is untried
  (`docs/environment.md`).
