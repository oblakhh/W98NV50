# Open points

The single list of what is known to be open in nv50-legacy: decisions
and hands-on tests for the owner, then the open work and the unanswered
questions of each part of the system. It is for whoever picks up the
next piece of work; the order of the larger work is `docs/roadmap.md`,
the design the items refer to is `docs/design.md` and the code folders'
`design.md` files, and the facts already settled are in the reference
documents each item names.

Each item has a bold title, a few lines on what is open, "Closes when"
and the evidence: the reference document and heading where what is known
already stands. Items marked **To verify** are believed done or harmless
but not shown; the ones only the owner can check are in the first
section. The numbered runtime questions keep their numbers from
`docs/ddi/questions-settled.md`, which code cites as "question 19".
Hardware behaviour that is seen and not explained stays in the "Not
understood" section of its `docs/hw/` document; this file has one
pointer line per document.

**The rule:** closing an item means its fact goes into the reference
document it names (with the method and date) and the item is deleted
here, in the same commit. A decision that matters later also gets a
line in `docs/history.md`. Test procedures live in `docs/testing.md`;
an item here only points at them.

Contents: Owner · GPU core · Display · VxD and DOS boxes · GDI driver ·
DirectDraw and Direct3D · Shaders · OpenGL · Driver tab · Windows
runtime · Applications · Tools, tests and environment

## Owner

### Decisions

- **OpenGL 1.4 on branch `gl14`, the accumulation buffer, gates
  8.6/8.8.** The OpenGL branches up to `gl-msaa` are signed off and in
  `main` (2026-11-25, decision log); `gl14` waits for the owner's review
  and merge, with the decisions taken without the owner
  (`docs/history.md` "Decision log" 2026-11-27 "OpenGL 1.4.0"). Still
  open: whether an accumulation buffer with its pixel formats is wanted
  (E2), and whether gates 8.6 and 8.8 are recorded from the runs on the
  branches or repeated with the owner at the screen. Closes when:
  decided, `gl14` merged or changed. Evidence:
  `docs/history/plans/gl11-plan.md` 9; `docs/history/plans/gl14-plan.md` 10;
  `docs/roadmap.md` item 2.
- **Rule 6 and the shadow framebuffer's copy.** The shadow framebuffer
  (roadmap item 4) copies a DOS program's dirty pages into VRAM from
  offset 0, where the VBIOS's VBE modes scan out: only bytes the program
  wrote, at the addresses it wrote, in a mode the VBIOS set for it,
  nothing above 16 MiB. Whether this reading of rule 6 (never touch the
  VRAM the VBIOS owns: the first 256 KB and the last 1 MB) holds is the
  owner's to confirm before step S3; also which other DOS games the plan tests and
  the default after S6. Closes when: decided and written into the plan.
  Evidence: `docs/plans/shadowfb-plan.md` 3.3, 15.
- **`ref/dumps/2026-11-08-nouveau-tmds.txt` is cited but not
  committed.** It exists (with its `.raw`) only in the reference host's
  checkout, yet `core/tests/test_disp.c`, `core/disp` and
  `docs/hw/display.md` cite it; only the owner changes `ref/`. Closes
  when: committed (and the `.raw` decided), or the citations say it is
  local. Evidence: `git status`; `docs/hw/card.md` "nouveau reference
  material".
- **`ref/README.md` says `dumps/` holds "the VBIOS image"**; it never
  did. Closes when: the owner corrects the sentence. Evidence:
  `docs/history.md` decision log 2026-10-30 (no VBIOS in git).
- **Upstream reports to file** (`issues/`, gitignored). Ready:
  `envytools-rnndb-vga-cr-start-address-and-g80-head-stat`,
  `nethid-i3-usb-unconfigured`, `nethid-win98-vm-first-test`,
  `openwatcom2-ox-mkfp-segment-dropped`,
  `ubuntu-driverctl-files-installed-at-root`,
  `vmdisp9x-ow2-segname-text-fixup`,
  `win98-quickinstall-eltorito-seabios-div0`. Drafts:
  `qemu-pam-readonly-kvm`, `vmdisp9x-vesamini-shutdown-hang-g92`,
  `vmhal9x-dx5-texblend-decalalpha-texturemin`. Closes when: each is
  filed or dropped.
- **Golden images.** Comparisons against Windows XP with NVIDIA's driver
  on the same card (`tests/golden/`, judged by
  `tools/capture/compare.py`) were planned in the design and none exists; the gates are
  judged by the test programs' own references and by eye. Wine's ddraw
  and d3d8 suites are the other outside reference (they need Unicode
  stubs or a separate KernelEx image; their cases are ported into
  d3dtest and d3d8test instead). Closes when: the owner takes the XP
  captures or drops the plan and `compare.py`. Evidence:
  `docs/testing.md` 5; `docs/compat.md` "Wine's test suites";
  `docs/environment.md` 5.21.
- **The live design document on claude.ai** is a snapshot of the old
  design document (archived as `docs/history/DESIGN-2026-11.md`). Refresh it from `docs/design.md` at milestones, or
  retire it with a pointer to the repository. Closes when: decided.
  Evidence: `docs/history.md` "Overturned and parked".
- **The game list.** DX6/7 and DX8 titles beyond the ones run so far
  are not chosen; users' reports after 0.9.0 may choose them. Closes
  when: the titles are named in `tests/games.md` and on the games disk.
  Evidence: `tests/games.md`; `docs/compat.md` "Overview".
- **Games for OpenGL gates 8.6 and 8.8.** Missing: Jedi Knight II, Star
  Trek: Elite Force, Medal of Honor: Allied Assault, Soldier of Fortune
  II, American McGee's Alice (8.6); Serious Sam: The First Encounter
  and The Second Encounter (8.8); also Unreal (gate 8.7 passed on Unreal
  Tournament alone) and the full Unreal Tournament 2003. The owner may
  supply Serious Sam and Soldier of Fortune II. What they need beyond
  today is in `gl/design.md` 13 and roadmap item 2. Closes when: each
  gate's games are on the games disk, or the gate is dropped. Evidence:
  `docs/design.md` "Phases and gates" (gates 8.6, 8.8); `docs/compat.md`
  "OpenGL in the games directory".

A second card, the GeForce 8800 GT, is roadmap item 3 with its plan in
`docs/plans/8800gt.md`, not an open point here.

### Hands-on tests

Procedures for the display tests are in `docs/testing.md` 3.5
"Hands-on display tests on a PC".

- **Rescan with real screens on the test PC.** Pulling and re-plugging
  the non-primary screen works (2026-11-19). Still to run, with the
  second screen plugged in after the start: steps 1-4 of testing.md 3.5
  "Screens plugged in while Windows runs" (port 2 found within 4 s;
  pulled; ports swapped and the primary moved; an analog screen found by
  EDID or the load test). Closes when: the four results are in
  `docs/hw/display.md` "Outputs and connectors". Evidence:
  `core/disp/design.md` 14.
- **Plain DOS against the DOS box.** The DOS-box figures (pacing, the
  white band of phase f, the 33 ms flips of phases p and n, frames from
  a wrong start) exist under Windows only; `VBEPACE 20 vtpnf` and `vf`
  from the DOS start-up entry tell which are the DOS box's and which
  the machine's (Duke Nukem 3D's 14 % of two-frame pictures). A probe
  for system-management interrupts belongs to the same run. Closes
  when: the figures are in `docs/hw/display.md` "Release and DOS boxes"
  and `docs/compat.md` "Duke Nukem 3D in a full-screen DOS box".
  Evidence: testing.md 3.5 "Plain DOS against the DOS box".
- **Windows after a write-combined DOS box.** Steps 1-3 of testing.md
  3.5 "The DOS box with the mini-VDD and write-combining" ran on the
  test PC (2026-11-19); step 4 (the desktop, a Direct3D game and a
  windowed DOS box behave as before) is not reported. Closes when:
  confirmed, or a regression is filed under "VxD and DOS boxes".
- **Tearing of the OpenGL swap** has not been looked at: with the wait
  the copy goes into the blank, without it the copy lands anywhere; no
  test sees either. `gldemo` draws a bar crossing the picture once a
  second for eyes or the webcam. Closes when: looked at once with vsync
  on and off, noted in `gl/design.md` 6.
- **3DMark2001 SE on the test PC with EIST and C1E as before.** With
  the BIOS at its defaults the score was 19981 against 20395; the
  driver's share (about 0.4 %) is fixed in d256cc8. A run with EIST and
  C1E set as on 2026-11-15 settles the PC's share. Closes when: the
  score is in `docs/compat.md` "3DMark2001 SE". Evidence:
  `docs/reference-setup.md` 4 "CPU power saving".
- **HPET on the test PC.** PCI cards hung Windows 98 until HPET was
  enabled and the phantom COM ports were removed in the same session
  (2026-11-15); which change mattered is not established. Closes when:
  HPET off with the COM ports gone is tried, or dropped as not worth a
  test. Evidence: `docs/reference-setup.md` 4.
- **The kit guide's unchecked points (question 34).** On the test PC:
  whether nv50core.vxd loads and logs while Windows runs vga.drv after
  `VGAMODE.REG`; whether `VGAMODE.BAT`'s real-mode REGEDIT import works
  from "Command prompt only"; that port 0xE9 reads 0xFF where nothing
  decodes it; the INF copy's name in `C:\WINDOWS\INF\OTHER\` with the
  0.9.0 Provider; the onboard graphics' state with PEG first. Closes
  when: each is checked and `install/BAREMETAL.md` sections 2 and 8 say
  it without "(not sure)". Evidence: `docs/ddi/questions-settled.md` 34.
- **The null-modem log.** `LOGCOM1.REG` (`LogTo` 7) sends the log to
  COM1 at 115200 8N1; the test PC needs a COM header bracket, the host a
  USB-to-serial adapter and a null-modem cable. Untried. Closes when: a
  boot's log arrives on the host. Evidence: `install/BAREMETAL.md`
  section 7; `docs/environment.md` 6.
- **The VM after a power-off of the reference host.** With "Init
  Display First: IGP" and the iGPU's VGA memory decode switched off at
  every VM start the picture is clean after warm boots; after a cold
  boot card A once gave a garbled dither (2026-11-06), before the decode
  was known. Closes when: a VM start after a full power-off shows a
  clean POST, start-up menu and desktop. Evidence:
  `docs/environment.md` 2, 5.7; `docs/hw/card.md` "Not understood".

## GPU core

- **System-memory buffers must be physically contiguous.**
  `os_pinned_alloc` asks `_PageAllocate` for PAGECONTIG because the core
  maps only contiguous system memory, so a large system-memory buffer
  can fail on a fragmented heap; no failure is on record. Closes when:
  the core maps page lists, or the largest allocation clients make is
  shown to succeed always. Evidence: `vxd/design.md` 13.
- **Fence waits spin.** FENCE_WAIT polls the fence page (a short spin,
  then 100 us steps up to the timeout) in ring 0 instead of sleeping on
  the card's interrupt. Closes when: a wait blocks on a semaphore the
  ISR signals, or the spin is measured to cost nothing that matters.
  Evidence: `core/fence.c`; `vxd/design.md` 3.
- **Interrupts held off for long stretches.** `nv50_core_init`, run-list
  updates and channel drains hold the core lock (interrupts off in the
  VxD) for up to 10-20 s on a failing channel; the fan tick cannot run
  meanwhile (it then leaves the duty where it was and logs its worst
  lateness a minute). Closes when: those waits run with interrupts on or
  are bounded to milliseconds. Evidence: `docs/hw/bringup.md` "Known
  gaps"; `vxd/design.md` 13.
- **Channel teardown drains only PFIFO.** `chan_drain` waits for the IB,
  the pushbuffer and CACHE1's DMA pointers; methods still in CACHE1 and
  work PGRAPH is executing are left to the context-save kick. A client
  fence before destroy is the reliable wait; the VxD's reclaim tests for
  idle twice, 2 ms apart. Closes when: the drain covers PGRAPH's work of
  the channel, or it is shown harmless. Evidence: `docs/hw/bringup.md`
  "Known gaps".
- **Card B's fan tachometer** (GPIO 7, FAN_TACH) is not read, so no RPM
  is reported; card A has no tachometer GPIO. Closes when: THERM_GET
  reports the RPM on boards with the GPIO (and `nv50tool therm` and the
  tab show it), or it is decided not to. Evidence: `docs/hw/card.md`
  "Board variants".
- Not understood (pointers): the 0x32ec run-list "pending" bit and
  PFIFO's TLB on a channel switch (`docs/hw/bringup.md`); IB entry bit
  63 (`docs/hw/registers.md`); CB_DATA's order against the draw before
  it, the ROP's float-to-8-bit rounding, what the ROP stores for X24,
  the compression enables and kinds 0x78 at MS1/MS2, and the untried
  CSAA, alpha-to-coverage, ZCULL and RT_PITCH_WITH_MSAA
  (`docs/hw/3d.md`), each with the probe that would settle it.

## Display

- **An analog screen pulled while it shows the desktop stays listed.**
  A DAC a head drives cannot be load-tested, so the screen counts as "a
  screen without EDID" from then on (`RELEASE-NOTES.md` "Known limits").
  Hotplug interrupts (the GPIO lines' interrupt, 0xe050/0xe054) are not
  used. Closes when: the hotplug interrupt or another test that works
  on a driven DAC tells the rescan the screen is gone, or it is recorded
  as an accepted limit. Evidence: `core/disp/design.md` 14;
  `docs/hw/display.md` "Outputs and connectors".
- **One failed start leaves Windows on vga.drv.** When the driver fails
  to start once, Windows switches to its 16-colour VGA driver and stays
  there at every later start (`RELEASE-NOTES.md` "Known issues"; the way
  back is `install/BAREMETAL.md` section 8). Whether the driver can
  avoid the switch (failing DriverInit in a way Windows retries) or put
  the colour depth back itself is not looked at. Closes when: looked at
  and fixed, or recorded as Windows' behaviour in `docs/ddi/runtime.md`
  section 12.
- **The VBE path's way back from a full-screen DOS box can fail.** In
  the reference VM with `NativeDisplay=0` (2026-11-16)
  `RestoreDesktopMode`'s 4F02h 0118h answers 014F and the desktop stays
  dark; the same answer met `gltest swap:mode`'s third mode set. The
  VBIOS's mode list changes with the displays; why it refuses is not
  known, and `RestoreDesktopMode` does not try `FallbackMode`. Closes
  when: the cause is known, or the return falls back to a mode the
  VBIOS takes. Evidence: `docs/hw/display.md` "Mode sets".
- **A native mode set that fails twice ends dark.** After the ladder's
  give-up the VBIOS's 4F02h answers 014F whatever the release leaves (an
  engine re-initialised without a mode and left running, left as it
  was, or released FULL: all three `DispFallback` values on the test
  PC, 2026-11-15); Windows runs on and a restart works. Next: a trace of
  0x610200, 0x6194e8, 0x610024 and 0x610030 during the failing 4F02h, or
  a fallback that does not depend on the VBIOS (a native set of a safe
  mode). Closes when: one of them gives a desktop. Evidence:
  `core/disp/design.md` 16; `docs/hw/display.md` "Recovering a wedged
  engine".
- **After the PDISPLAY reset only the VBIOS's POST brings the picture
  back** (card B, 2026-11-18: the reset frees a channel busy for good,
  the next set errors at UPDATE, the whole POST recovers it). Not
  tried: the display scripts alone (no memory and clock init, so usable
  under a running Windows), and nouveau's unstick bits
  0x800000/0x600000 as a lighter way out. Until then the reset (rung 3)
  stays off the ladder. A card session on Linux, kept for a session
  with the owner at the screen. Closes when: measured and recorded.
  Evidence: `docs/hw/display.md` "Recovering a wedged engine";
  `docs/testing.md` 2.3 `disp-reset`.
- **After a give-up the native path stays off until Windows restarts.**
  The core marks the path FAILED and nv50.drv keeps the VBE path,
  although after give-up B the engine would take a set again. Closes
  when: a later native set is tried (at a DOS-box return or a settings
  change), or this is decided final. Evidence: `core/disp/design.md` 16.
- **Give-up C's log line names the wrong state.** When give-up B's init
  fails the ladder ends in give-up C, whose label says "busy for good"
  although the engine reads idle (`nv50tool native-set --fail-init 3`,
  card B, 2026-11-15; `core/disp/native.c` `GIVE_UP_C`). Closes when:
  the label names the path taken and a unit test checks the line.
- **To verify: the ladder's rung 2 and give-up C in the reference VM**
  (`DispTest` 0x0401 as a session's last test: a dropped stage-1
  request). Under Linux the stage-2/3 drops are measured, and the early
  take does not kill a set there, so rung 1 after it is measured in the
  VM only. Closes when: one run is recorded in `docs/hw/display.md`
  "Recovering a wedged engine".
- **To verify: an analog screen on port 1.** Our EDID read and load test
  with an analog screen are measured on port 2 only; under nouveau port
  1's analog DDC answered without an EDID. Closes when: `disp-probe`
  with the analog monitor on port 1 is recorded in `docs/hw/display.md`
  "Outputs and connectors".
- **To verify: the refresh nobody chose.** An analog secondary and
  Display Properties' "Optimal" get the preferred timing's rate, or the
  highest at or below it (`optimal_hz`, unit-tested); no run on a real
  screen is recorded (expected: an analog LCD as the secondary at
  60 Hz). Closes when: one run per screen kind is in
  `docs/hw/display.md` "The display policy, as verified on the card".
- **To verify: flip pacing with the second screen on.** A two-head
  UPDATE completes after the later of the two heads' blanks, so flips
  may follow the slower screen. Closes when: `ddtest vsync` and `rate`
  with the second screen at another refresh are recorded in
  `docs/hw/display.md` "Flip pacing measured".
- Not understood (pointer): `docs/hw/display.md` "Not understood" (bit
  25 of 0x610200, what 4F02h checks, the 640x480 of a DOS box after the
  driver, USEVM, the TMDS diff's bits, head 0's latch during a two-head
  UPDATE and the UPDATE queue's depth, the HIRES LUT's indexing, VGA DAC
  writes in direct-colour VBE modes, the dead BAR page tables after a
  POST, the capture device's YCbCr).

## VxD and DOS boxes

- **OpenGL across a DOS-box switch with the mini-VDD.** The mini-VDD
  reports the screen lost in PRE_HIRES_TO_VGA, before the VBIOS's mode
  set; `gltest swap:` has not run since (2026-11-19), and on the VBE
  path (`NativeDisplay=0`) the report is right by the code only. Closes
  when: `gltest swap:` passes in the reference VM on both paths
  (`tools/vm/gl-dosbox.sh`). Evidence: `vxd/design.md` 11;
  `docs/ddi/runtime.md` 15a.
- **To verify: a DOS box started full screen by a PIF.** Graphics-mode
  DOS programs and Alt+Enter work; a PIF set to full screen is untried.
  Closes when: one run in the reference VM or on the test PC is in
  `docs/hw/display.md` "Release and DOS boxes".
- **Where a scaled raster takes the display start.** The mini-VDD's
  commit avoids the two lines before the picture's height, measured for
  unscaled rasters only (the test PC shows its DOS box's 800x600 scaled
  into 640x480); since the commit goes through the CRTC mirror no wrong
  frame is seen. Closes when: `DosFlipTest` finds the line on the test
  PC's screen (testing.md 3.5) and `docs/hw/display.md` "Display start
  (VGA CRTC)" records it.
- **A killed owner with an interrupt pending costs the next boot
  minutes.** A session that ends normally leaves nothing armed; after a
  killed QEMU or Linux tool with a source pending, Windows crawls
  through the interrupt storm from VPICD's start until the VxD's open
  unarms it (263 s in the reference VM). Ending it earlier needs the
  unarm in a static VxD's Sys_Critical_Init; untried: "Restart in
  MS-DOS mode" and the test PC (a PC's reset clears the card). Closes
  when: the unarm moves earlier, or the case is judged VM-only.
  Evidence: `docs/hw/display.md` "What survives the VM's POST".
- Columns written into the VBE framebuffer stay at 96 ns a byte even
  with write-combining: that is roadmap item 4, the shadow framebuffer
  (`docs/plans/shadowfb-plan.md`), not an item here.

## GDI driver

- **CPU drawing right after GPU drawing is slower for a while** (95-103
  ms against 77 ms in gdibench); the MMU/TLB hypothesis is untested.
  Closes when: the cause is measured, or it no longer reproduces on the
  test PC. Evidence: `docs/hw/2d.md` "Not understood".
- **18-20 us of CPU per back-to-back small GPU operation** (10 us with
  the GPU idle): not the fence, not the surface setup; the kick, the
  BAR1 writes or the GPU. Closes when: profiled and attributed.
  Evidence: `docs/hw/2d.md` "Not understood"; `docs/hw/bringup.md` "Not
  understood".
- **GDI and DirectDraw channels are ordered only by fence waits** (a HAL
  blit touching the primary waits for GDI's fence and its own); an
  asynchronous primary would need a lock shared by nv50.drv and the
  HAL. Closes when: a measurement asks for the lock, or it is declared
  enough. Evidence: `drv16/design.md` 3; `hal32/design.md` 6.
- Not understood (pointer): PGRAPH DATA_ERROR 0x38 after a depth change
  is avoided, not explained (`docs/hw/2d.md`).

## DirectDraw and Direct3D

- **Direct3D features not offered until a game needs them:**
  COLORKEYBLENDENABLE (keyed texels are discarded as without it, logged;
  keys on bump and DXT textures are ignored), vertex blending
  (`wMaxVertexBlendMatrices` 0, blend weights and tweening refused),
  range fog, edge antialiasing (D3DRENDERSTATE_ANTIALIAS is ignored),
  and D3DRS_WRAP0-7 / WRAPU/V (the G92 has no cylindrical interpolation;
  it would take per-triangle coordinate fixes). Closes per feature: a
  game of the list needs it and a d3dtest or d3d8test scene backs the
  cap (rule 1). Evidence: `hal32/design.md` 24, 25;
  `shader/frontend/design.md` 8.
- **Lines follow the hardware's (GL) rules**: D3D's last pixel and row
  choice differ in 11 pixels of d3dtest's line scene (a known gap the
  test reports). Closes when: the HAL emulates D3D's line rules (for
  instance by quads), or a game is seen to need it.
- **The dither runs before blending** (in the pixel program; hardware
  dithers the blend's result), so a blended draw dithers its source
  only. Closes when: a game shows banding from it, or it is dropped as a
  design limit. Evidence: `hal32/design.md` 24 "Dither".
- **Every kick ends with REF_CNT, which drains the GPU** (a bubble per
  DrawPrimitives2 call; 258 kicks a frame in one 3DMark2001 test). A 3D
  QUERY_GET release fence would not drain, but whether it lands only
  after the 2D-engine copies before it is not measured. Closes when:
  measured on the card (a large 2D copy, then QUERY_GET, the
  destination's last line read when the query lands) and, if it holds,
  switched. Evidence: `hal32/design.md` 27; `docs/hw/bringup.md` "Not
  understood".
- **No performance pass.** Render-target shadows are copied to the
  linear surface on every Flip, Lock and Blt; DXT rows under 64 bytes
  and system-to-video blits go through the CPU; textures have no fence
  of their own; the 256 KB pushbuffer makes the CPU wait up to 17 times
  a frame in 3DMark2001's Lobby. Closes when: a profile of the game list
  shows which matter and they change, or they are judged not worth it.
  Evidence: `hal32/design.md` 26, 27.
- **The 16-bit Z lock's remaining cost** (Motorhead at 1600x1200: the
  lock 4.07 ms, 142 fps, 280 with the lock refused): the wait for the
  frame's draws (about 2 ms), the conversion pass (0.64 ms) and the copy
  (1.34 ms at 2.9 GB/s), serialised in PGRAPH. A VRAM twin read through
  BAR1 would suit short locks; the write-back's comparison (0.7 ms of
  CPU) could move to the card. Not tried. Closes when: tried and
  measured, or dropped. Evidence: `hal32/design.md` 14;
  `docs/compat.md` "Motorhead".
- **Only 16-bit Z buffers can be locked**: 24/32-bit, stencil and
  multisampled ones answer DDERR_CANTLOCKSURFACE (logged). Closes when:
  a game that locks one is seen and the twin is extended. Evidence:
  `hal32/design.md` 14.
- **Z compression at 1x and 2x** (kinds 0x40/0x41/0x60/0x61): 1.4-2.1x
  faster at 1x with tags on the card, not run for correctness; the
  HAL's 1x Z buffer is the application's CPU-mapped surface, so it would
  need a GPU-only Z with copies on Lock. Z32_S8_X24 DOUBLE traps.
  Closes when: `shader-gpu comp zeta` passes at 1x/2x and the HAL
  allocates such a Z, or the item is dropped. Evidence:
  `docs/hw/3d.md` "Depth".
- **FSAA follow-ups**: one shared 8x intermediate instead of one per
  shadow (12 MB at 1024x768x32 per chain); forcing also on an
  application's offscreen DDSCAPS_3DDEVICE target of the display's size
  (windowed games); a Z companion's contents across 1x/MS binds
  (undefined depth if a game interleaves render-to-texture and the back
  buffer with one Z and no clear; logged once a surface);
  alpha-to-coverage (`MULTISAMPLE_CTRL` bit 0) as a tab option; a
  setting change applies at the next chain. CSAA is out of scope.
  Closes per item when done or dropped. Evidence: `hal32/design.md` 15.
- **Fault answers no fault has exercised.** Clear, Clear2 and
  SetRenderTarget are never called by the runtime (every interface
  sends clears and targets as tokens), so their frames are untested;
  DriverInit's and DllMain's frames are covered by the gates passing
  with them, not by an injected fault. Closes when: a runtime path that
  calls them is found and `haltest fault arm` drives it, else stays a
  known limit. Evidence: `hal32/design.md` 4; `docs/ddi/runtime.md` 10.
- **3DMark2001 SE scores 0.2 % lower with the fault frame** (four pairs
  of runs, both orders, -0.14 to -0.27 %), a hundred times its measured
  cost (4.2 ns an entry, about a million entries a run). Inside the
  0.5 % criterion; the cause is not known (stack depth, alignment,
  `hal_call`'s extra call level?). Closes when: the HAL's profile on a
  pair of runs, or a variant of `hal_call` inlined into the wrappers,
  explains it. Evidence: `hal32/design.md` 4; `docs/compat.md`
  "3DMark2001 SE".
- **To verify: a stack overflow inside the HAL** is not tested: whether
  Windows 98 dispatches it to the fault frame at all. Closes when: a
  `sehtest` case shows it. Evidence: `hal32/design.md` 4.
- **The HAL's own records of a process nobody cleans up after**: its
  SURFRECs, `vid_used`, contexts, state blocks, vertex declarations and
  shader tokens stay until the table or arena is full (the VxD reclaims
  the buffer objects). Exact reclaim would need the clients' emitted
  fences in the core. Closes when: the HAL reclaims by process (for
  instance at the next entry after `hal_process_alive` fails), or it is
  decided against. Evidence: `hal32/design.md` 1.
- **GDI drawing the shadow's check does not see**: drawing that goes to
  the DIB engine without nv50.drv's BitBlt and ExtTextOut (Output,
  StretchBlt, StretchDIBits, a stretched wallpaper) is not counted, so
  a render target's shadow may still be flipped over it; a desktop
  repaint counts through its icons, labels and taskbar. Closes when: a
  case is seen and nv50.drv counts those paths too. Evidence:
  `hal32/design.md` 13.
- **The VBE path's flip chains stop at 16 MB**: a flip there moves the
  VGA CRTC start, which nothing has driven past 16 MB of VRAM, so
  nv50.drv hands the HAL only the window's first 16 MB (two
  1600x1200x32 buffers, three at 1280x1024x32). Closes when: a start
  beyond 16 MB is tried on the VBE path (`ddtest flipat`) and the cap
  follows the result, or the VBE path is judged not worth it. Evidence:
  `hal32/design.md` 7; `drv16/dd.c` `dd_fb_changed`.
- **One display start pending at a time**: a third buffer does not
  queue a second flip. Queuing two starts needs the EVO UPDATE queue's
  depth measured first; a GPU-side flip (an EVO base channel per head
  acquiring a semaphore the render channel releases) or the VxD writing
  the queued start from the vblank interrupt are the further options,
  not needed while the lead bound holds. Related: under vsync off a start
  that no later HAL call writes (an application's last flip before a
  static loading frame) stays pending (`ddtest vsync` reports it as an
  info line); the VBE path could write it at once. Closes when: a game
  shows a frame of latency, a missed start or a stuck frame that
  matters, or dropped. Evidence: `hal32/design.md` 7.
- **A game's gamma ramp is lost at a D3D8 Reset or a DirectDraw mode
  change** (every mode set loads the identity) until the game sets it
  again; the VBE path has no gamma by design. Closes when: the ramp
  survives a mode set of the same process, or games are shown to set it
  again. Evidence: `hal32/design.md` 9; `drv16/design.md` 10.
- **To verify: CPU copies onto GDI's screen and the software cursor.**
  The HAL's system-to-video SRCCOPY with a clip list does not exclude
  the software cursor (the VBE path only; the native path has the
  hardware cursor). Closes when: tried with the cursor over the
  destination on the VBE path, and fixed if it smears. Evidence:
  `docs/hw/2d.md` "DirectDraw on the 2D engine (nv50hal.dll)".
- **DirectDraw blits left to the emulation**: ROPs other than SRCCOPY,
  destination colour keys (NV50_2D's source keying matches DirectDraw,
  measured), key ranges, mirroring, keyed blits from surfaces with
  alpha. Correct, but on the CPU. Closes when: a game needs one and it
  moves to the 2D engine with a ddtest case. Evidence:
  `hal32/design.md` 6; `docs/hw/2d.md`.
- **Overlays are not offered** (DDOverlay says "no overlays"; Mosquito
  not run). Whether the NV50 overlay channel scales YUV the way
  DirectDraw expects is not measured; no game on record needs it.
  Closes when: a game needs it and the overlay channel is measured, or
  declared out of scope. Evidence: `hal32/design.md` 25.
- **To verify: the VBE path's VRAM budgets.** With the 16 MiB instance
  carve-out the arithmetic gives 240 / 702 MB on the VBE path; the
  native path's 225 / 717 MB is read from a log, the VBE one not. Closes
  when: a `NativeDisplay=0` boot's `VRAM budgets:` line is read.
  Evidence: `docs/hw/bringup.md` "Instance memory and the VRAM heap".

## Shaders

- **The texture-register group rule rests on one A/B in the guest**
  (3DMark2001's Advanced Pixel Shader water: 0 faulty blocks with
  aligned texture blocks against 18, PsDebug 0x10, 2026-11-08). Not run:
  PsDebug 0x30 (old placement plus a wait after every fetch: none
  expected), and a `make hw-test` probe of two fetches in flight sharing
  a group, the second from a large texture at scattered coordinates,
  counting pixels that hold the second fetch's coordinates. Closes
  when: the probe is in `shader-gpu assume`. Evidence:
  `docs/hw/3d.md` "Not understood"; `shader/backend/nv50/design.md` 5.
- **The fragment position input is checked on the card only at w = 1.**
  Table fog behind a vertex shader and the 16-bpp dither read it; z
  passes the `10_epilogue` fixtures, x and y are confirmed through the
  dither's 4x4 pattern in the guest, and four of the 179 fixtures
  (position x, y or 1/w != 1) are skipped by the card runner
  (`shader/tests/gpu/gpu_stage.c`). Closes when: the runner draws those
  fixtures at their w and position and they match the interpreter.
  Evidence: `shader/backend/nv50/design.md` 2.
- **`shader-gpu ff` logs render-target faults**: 567 times in one
  `make hw-test` run (2026-11-15) `gr: TRAP_PROP ... RT_FAULT` and `fb:
  trapped write ... [PAGE_NOT_PRESENT]` at a 4 KiB buffer of the test;
  the verdicts are unchanged (63834 checks, 0 fail). Which draw of
  `ff_gpu.c` renders into an unmapped target is not looked at. Closes
  when: the draw is found and the log is clean.
- **Backend encodings and paths without a measurement or a test**: the
  16-bit address wrap of relative constant reads beyond +-4096 (from
  isa.rst), Mesa's `exit` with predicate 0 (not emitted), `interp cent`
  (encoded per g80.c, never emitted), and several colour outputs (laid
  out by `link.c`, produced by no front end). Closes when: a
  `shader-gpu assume` probe or a test covers each, or the unused ones
  are removed. Evidence: `shader/backend/nv50/design.md` 1, 4, 7.
- **32-bpp targets ignore DITHERENABLE** on the understanding that
  NVIDIA's drivers of the time dithered below 8 bits a channel only;
  that is not verified. Closes when: compared with a GeForce-era card
  or its documentation, or a game shows banding at 32 bpp. Evidence:
  `shader/frontend/design.md` 4 (the key's `dither`).
- **Six ps/vs 1.x interpretations have no Windows or reference result**:
  texbeml's clamped luminance, texcoord's w = 1, texkill in 1.0-1.3
  testing the coordinate, texm3x3spec/vspec without normalisation,
  ps/vs 1.0 as 1.1, texm3x2depth writing its register. Closes when: each
  is compared with Windows (a DX8 reference rasterizer or a GeForce-era
  card), or a game shows one wrong. Evidence: `shader/ir/design.md` 14.
- **Fixed-function choices without a Windows result**: PREMODULATE as
  `a1 * texture(s+1)` (its cap stays unadvertised until checked), the
  undivided view position for lighting and texgen under a non-affine
  view matrix, the missing-texture rule for implicit readers, and the
  interpretations listed in the front end's design. Closes when: each is
  compared with Windows output or Wine records one. Evidence:
  `shader/frontend/design.md` 6, 7.
- **Flat shading, what is not covered**: flat lines and points under
  perspective have no scene (`basic/flat` draws them at w = 1); vertex
  fog stays interpolated under D3DSHADE_FLAT (the reference
  rasterizer's flat fog is not compared); the fixed-function pixel
  programs double when a program switches the shade model with
  otherwise equal state (the key bit `flat`). Closes when: a scene
  covers flat lines and points under perspective and the fog question
  is compared. Evidence: `shader/backend/nv50/design.md` 2.
- **Direct3D's table fog takes |z| or |w| per vertex**
  (`shader/frontend/ffvs.c` `gen_fog`): a triangle crossing z = 0 or
  w = 0 before the near plane cuts it gets the interpolation of the
  vertices' absolute values (Mesa issue 15407; OpenGL takes |z| per
  fragment). What GeForce 8 Windows drivers did is not known; changing
  it changes Direct3D's programs (test_ffkeys' digest). Closes when: a
  Direct3D game shows it, or Windows output is compared. Evidence:
  `shader/frontend/design.md` 5.

## OpenGL

- **Anisotropy on 3D textures**: a 3D texture is filtered isotropically,
  whatever the application or the tab's forced level asks, because no
  anisotropy is measured on THREE_D textures. Closes when: a `gl-gpu`
  probe or scene shows what the TSC's anisotropy does on a THREE_D TIC,
  and gl/ follows it or the rule stays with the evidence. Evidence:
  `gl/design.md` 5.
- **glCopyTexSubImage3D goes through the CPU**: it takes the read-back
  path only, although the 2D engine can write a destination slice (only
  its source must be layer 0). Closes when: a program needs it faster, or the blit
  path writes the slice. Evidence: `gl/design.md` 5; `docs/hw/3d.md` "3D
  textures".
- **The limits left until a program needs them**: what is refused and
  the limits left by demand (combine's operand limits, the lighting
  limits, read-backs, one GL thread at a time, no application
  multisampling, the WGL extension strings) are each described in
  `gl/design.md` section 12. Closes per item: implemented with its
  `gl-gpu` scene and `gltest` case, or recorded as an accepted
  exception. Evidence: `docs/roadmap.md` item 2; `gl/design.md` 12.
- **A 1D texture's mip level follows t**: it samples a 2D texture of one
  row, and the hardware's level of detail counts a t that varies across
  the primitive. Closes when: t is replaced by a constant for 1D units
  (a key or coordinate change) with a `tex1d` scene that varies t, or a
  program shows it does not matter. Evidence: `gl/design.md` 12.
- **glCopyPixels of colours goes through the CPU**: the source is read
  back, transferred and uploaded again, also when no transfer operation
  is set, where a 2D-engine copy into the scratch texture would do.
  Closes when: the copy without transfer takes the 2D engine and
  `copypix` passes on the card and in the guest, or a program shows the
  CPU path is fast enough. Evidence: `gl/design.md` 5.
- **The cost of the list branch in every list-able entry is not
  measured** (`glVertex3f` among them). Closes when: the Quake 2, Quake
  III and Unreal Tournament time demos run within the noise of
  `docs/compat.md`; if not, the hot entries get a second table reached
  through a context pointer. Evidence: `gl/design.md` 7.
- **Two-sided lighting and the position's w, cases without a scene**:
  points under two-sided lighting and polygons in `GL_POINT` mode, and
  primitives with w = 0 or with w of mixed signs, are drawn but judged by
  no scene. Closes when: `light` and `xform` scenes judge them on the
  card and in the guest. Evidence: `gl/design.md` 5;
  `docs/hw/3d.md` "Two-sided colours".
- **The cost of selection and feedback**: every draw in these modes
  allocates about 124 bytes a vertex and sets the pipeline up per vertex.
  Closes when: a program that picks or feeds back large meshes is timed,
  or the allocation and setup go once a draw. Evidence: `gl/design.md`
  5.
- **The CPU vertex pipeline sets up its lights per vertex.**
  `gl_tnl_vertex` derives the lights and the normal matrix from the state
  at every call; feedback of a large lit mesh would want the setup once a
  primitive (`swtnl.c` has `setup()` and `struct tnl_setup` for that
  split). Closes when: selection and feedback call a split setup, or
  their timing shows it is not needed. Evidence: `gl/design.md` 5.
- **A mipmapped cube map is not judged on the card or in the guest**:
  the `cube` scenes sample level 0; the levels of each face and
  `GL_TEXTURE_BASE_LEVEL`/`MAX_LEVEL` on cube maps have host tests
  only. Closes when: a `cube` scene samples a mip level on the card and
  in `gltest`. Evidence: `docs/hw/3d.md` "Cube maps".
- **To verify: an incomplete cube map before an enabled complete 2D
  texture leaves the unit off** (GL 1.3 3.8.15/3.8.10; Mesa takes the
  next complete target). What NVIDIA's drivers of 2003 did is not
  known. Closes when: a program shows which one it expects. Evidence:
  `gl/design.md` 12.
- **GL's switch point c = 0.5** (LINEAR magnification with
  NEAREST_MIPMAP_* minification): what the card does for lambda in
  (0, 0.5] is not measured; the scenes keep away from it. Closes when: a
  scene measures it and gl/ follows GL there or records the difference.
  Evidence: `gl/design.md` 12.
- **Anisotropy on a point minification.** gl/ and the HAL leave
  anisotropy at 1 for GL_NEAREST and GL_NEAREST_MIPMAP_* (the extension
  allows it); what the G92 does with MIN_FILTER_NEAREST and the
  anisotropy bits is not measured. Closes when: measured on the card and
  recorded in `docs/hw/3d.md`. Evidence: `gl/design.md` 12.
- **To verify: the swap's vsync wait on the test PC.** The ICD polls the
  line counter for the blank (35 of 1235 lines natively, 0.47 ms), and a
  poll that steps over it copies within the first sixteenth of the frame
  past it (a tear in the picture's top sixteenth at most). In the VM one
  Quake 2 run under host load made 40.5 fps instead of 60 (279 of 883
  blanks missed, before the late copy); the Serious Sam TSE demo with
  vsync held 0.04 % of its frames a refresh more with the late copy
  against 0.47 % without, and 54 of 16565 copies went after the blank.
  Closes when: a run on the test PC shows no missed blanks and no late
  copies, or the copy waits for the blank on the GPU (a vertical-blank
  interrupt in the VxD releasing a semaphore the channel acquires: no
  poll, no tear). Evidence: `gl/design.md` 6; `docs/compat.md` "The
  Serious Sam demos: the revolver's flash and the dips".
- **Forced FSAA, not done or not judged**: a resolve straight into the
  window (one pass less; the copy is 0.37 ms a frame at 1024x768x32 on
  card B, about 5 % of Quake III's frame at 4x); point and line
  smoothing are off under a forced level, and fractional widths and
  sizes go in coarser steps there; a changed
  setting reaches a live window only at its next size; the 128 MB VRAM
  margin is a guess, the check counts only the buffer objects that
  exist, and its fallback ran on the host only (on the 1 GB card the
  largest case, 1600x1200x32 at 8x, takes 198 MB and fits); the tab's
  cost line is Direct3D's (two back buffers and Z, `nv50_fsaa_cost`),
  while a GL window takes one multisampled colour buffer, its
  single-sampled picture and Z; no forced-FSAA run on the test PC.
  Closes per item. Evidence: `gl/design.md` 6, 12;
  `docs/compat.md` "Forced FSAA in the OpenGL games".
- **A buffer object for every texture, also 1x1**: the Serious Sam TSE
  demo deletes and makes small textures as it plays (its shadow maps);
  each new chain is a `BO_ALLOC` (35 us to 1.6 ms, the long ones while
  the GPU is busy; a free unmaps, and the core's TLB flush waits for
  PGRAPH to go idle), so a frame that makes 70 of them spends 4 ms there.
  Closes when: small chains come from a shared buffer (or freed chains
  are reused by size) and the demo's frames that make textures stay
  under a refresh, or a game shows it does not matter. Evidence:
  `docs/compat.md` "The Serious Sam demos: the revolver's flash and the
  dips"; `core/gr.c` `nv50_gr_tlb_flush`.
- **An optional Quake 2 extension is not built**:
  `GL_SGIS_multitexture` (Quake 2 uses it when offered;
  `GL_EXT_point_parameters` is GL 1.4's row and draws its particles).
  Closes when: it is built with its scene and `caps.c` row, or recorded
  as not planned. Evidence: `gl/design.md` 13; `docs/compat.md` "The
  OpenGL programs at GL 1.4.0".
- **The Unreal engine's bound on `GL_EXTENSIONS`**: Unreal Tournament
  436's and Deus Ex 1.112fm's OpenGLDrv fault at start-up after logging a
  1015-byte string and run with 984 and 978 bytes; where between the
  limit lies, and what in the engine overflows (the logged line is 1037
  characters), is not measured, so `GL_IBM_texture_mirrored_repeat`
  waits in `caps.c`'s `pending[]` and any new name must keep the string
  at 984 bytes or less until then. Closes when: the limit is measured
  (a build padding the string byte by byte, or a read of Core.dll's
  log path) and recorded in `docs/compat.md`, and the IBM name is
  reported or dropped by it. Evidence: `docs/compat.md` "The OpenGL
  programs at GL 1.4.0".
- **Paul's Projects' shadow-map demo on its 8-bit path draws 9 frames
  a second** (570 on its 24-bit hardware path, 8.6 at GL 1.3.0 too):
  which call of that path takes the time is not known. Closes when: a
  profile (`tools/vm/eipsample.py`) names it and it either takes the GPU
  or is recorded as a CPU path. Evidence: `docs/compat.md`
  "The OpenGL programs at GL 1.4.0".
- **To verify: two 3D contexts under load at once.** A GL program and a
  Direct3D program drawing at the same time (two channels, two PGRAPH
  contexts switching) are on record only with test loads (four channels
  for two minutes). Closes when: `gltest` beside `d3d8test`, or a game
  beside 3DMark, runs clean. Evidence: `docs/hw/bringup.md`.

## Driver tab

- **The GeForce page logs only to port 0xE9**, so on a PC its lines are
  lost (nv50.drv and the HAL use the VxD's log ring there). Closes when:
  `plog` follows `LogTo` through LOG_WRITE as the other clients do.
  Evidence: `tab32/nv50cpl.c`; `vxd/design.md` 8.
- **No Windows 98 SE export list for comctl32**, so the tab binds
  `CreatePropertySheetPageA` with GetProcAddress instead of importing it
  under `check_imports.py`'s audit. Closes when: the list is made from
  the reference VM's COMCTL32.DLL and the tab imports it. Evidence:
  `tab32/README.md`; `tools/win98/exports/`.

## Windows runtime

The numbered questions are `docs/ddi/questions-settled.md`; what is
known of each is there and in `docs/ddi/runtime.md`.

- **Question 1: the DXVERSION a DX7 application sends.** DX8
  applications send 0x802; whether a DX7 application sends one on the
  9.0c runtime, and which, is not recorded. Closes when: a `d3dtest`
  run's log is read for the line.
- **Question 4: NOTHANDLED for a GetDriverInfo2 type.** The runtime
  goes on when a type is answered HANDLED with DDERR_CURRENTLYNOTAVAIL
  (the HAL's answer); its reaction to DDHAL_DRIVER_NOTHANDLED is not
  known, and nothing depends on it. Closes when: a test build answers
  NOTHANDLED once and the log shows what follows.
- **Question 5: DriverInit's return value.** DriverInit returns 1;
  whether ddraw passes it on as GetDriverInfo's dwContext and
  GetHeapAlignment's dwInstance is not known. Closes when: the HAL logs
  dwContext and compares it with its return value.
- **Question 13: world-matrix numbering.** SETTRANSFORM's world
  matrices come as D3DTRANSFORMSTATE_WORLD (1, 4, 5, 6) or
  D3DTS_WORLDMATRIX(n) (256 + n); which form each DX version sends is
  not recorded (Sega Bass Fishing: 1). The HAL takes both. Closes when:
  `d3dtest` and `d3d8test` runs log the types.
- **Question 14: render states 61 and 62.** When the runtime sends
  EVICTMANAGEDTEXTURES and SCENECAPTURE, and with what values, is not
  recorded. Closes when: the DP2 log of a DX7 sample and a DX8 game is
  read for them.
- **Question 15: lpdwRStates.** Whether the driver must mirror render
  states into the runtime's array (DX7) or for DX8 contexts; the HAL
  does not, and nothing has missed it. Closes when: GetRenderState after
  a DP2 state change is checked in `d3dtest`.
- **Question 16: vertex and command buffer swapping.** The runtime
  accepts a driver that swaps nothing; when a DX6/7 application gets
  user-memory vertices (Sega Bass Fishing's flags 0x9), what swapping
  gains and what dwVertexLength/dwReqVertexBufSize mean then is not
  known. Closes when: a test build swaps and logs.
- **Questions 19 and 21: DX8 vertex and index buffers in VRAM.** Without
  the D3DBuffer callbacks (DDHAL_DDEXEBUFCALLBACKS) DX8 buffers stay in
  the runtime's system memory, every draw copies its vertices into the
  ring and pushes indices inline, and the driver sees no Lock. Not
  known: which callbacks create the buffers once registered, what
  dwLinearSize holds, whether the Locks then reach the driver with
  DISCARDCONTENTS/NOOVERWRITE. Closes when: a test build registers the
  callbacks and logs a DX8 sample's buffers, and the HAL owns them or
  it is decided against. Evidence: `hal32/design.md` 17, 27.
- **Question 22: the two format lists.** Whether the DX8 GETFORMAT list
  must repeat lpTextureFormats, and what dwPrivateFormatBitCount does on
  9x; the HAL keeps both in step. Closes when: a test build drops a
  format from one list and a DX7 and a DX8 program enumerate.
- **Question 23: ZPixelFormats with a DX8 format list.** Whether
  GUID_ZPixelFormats is still asked when the DX8 list has ZSTENCIL
  entries. Closes when: the GetDriverInfo log of one DX7 and one DX8
  program is read.
- **Question 25: gamma caps.** Whether DirectDraw offers
  IDirectDrawGammaControl and d3d8 forwards SetGammaRamp without
  DDCAPS2_PRIMARYGAMMA / D3DCAPS2_FULLSCREENGAMMA. Closes when:
  `gammatest` runs on the VBE path, where the caps are off, and its
  "skip" lines are read.
- **Question 26: the gamma ramp at release.** DirectDraw puts the
  identity back when the primary is released; whether d3d8 does at
  device Release and DDHELP for a killed process is not known (the
  VxD's own reset after a kill hides it). Closes when: `gammatest` runs
  with the VxD's reset switched off.
- **Question 27: ContextCreate's interface numbers.** Observed 0 (DX3),
  1 (DX5), 3 (DX7), 4 (DX8), and 3 for Sega Bass Fishing, which is
  recorded as a DX6 application that gets hardware T&L, while DX6
  interfaces get none. Closes when: the ContextCreate lines of `d3dtest
  legacy`'s L3 and L2 scenes are read.
- **Question 28: DX9 applications on the DX8-level device.** Which
  tokens reach the driver for a d3d9 program's vs_1_1/ps_1_1, whether
  `dcl` tokens are stripped, whether GETD3DCAPS9 is needed; nothing DX9
  has been run (the DX9 SDK samples neither), and whether Max Payne 2
  renders through d3d8.dll or d3d9.dll is not recorded. Closes when: a
  d3d9 build of a d3d8test scene runs with the HAL's token log on.
  Evidence: `docs/ddi/runtime.md` 8.
- **Question 30: legacy state translation.** Which TEXTUREMAPBLEND
  values and DX5 filter and address states the runtime turns into stage
  states itself (it does MODULATE for Motorhead); both paths work.
  Closes when: the HAL's `legacy:` lines of a `d3dtest legacy` run are
  read.
- **Question 35: NVIDIA's fog interpolation.** Whether NVIDIA's Windows
  driver of the time interpolated fog z linearly on the screen or
  perspective-correctly under varying rhw (nv50-legacy does the
  latter). Closes when: a capture of a fog scene under NVIDIA's driver
  on a GeForce 8 is compared.
- **Fixed-function declarations with vertex shaders offered.** The DX8
  runtime refused SKIP and non-FVF types for fixed-function processing
  (d3d8test's probe of 2026-11-07, before VertexShaderVersion was set);
  whether it still does is not run. Closes when: the probe runs again
  and the answer is in `docs/ddi/runtime.md` 6.
- **DriverInit's repeats.** DriverInit runs once in a boot with many
  windowed DirectDraw objects and 32 times or more in one 3DMark2001 SE
  run; whether a mode change or exclusive mode brings it is not known.
  Closes when: ddtest's exclusive-mode and mode-change cases are counted
  against the log. Evidence: `docs/ddi/runtime.md` 2.
- **To verify: what serialises the HAL's entries across processes.**
  Entries without the Win16 lock never overlap (`haltest stress`,
  2026-11-14); DirectDraw's own cross-process critical section is the
  presumed cause. Closes when: DDRAW.DLL's entry stubs are read in a
  disassembly, or a held lock is observed. Evidence:
  `docs/ddi/runtime.md` 5.
- **The Win16-lock census of games.** Which entries a DX7 and a DX8
  game send without the Win16 lock (3DMark2001 SE's are recorded);
  GetFlipStatus and DllMain are not counted. Needs hands on the
  keyboard. Closes when: `LockCensus` 1 over one DX7 and one DX8 game of
  `tests/games.md`, the counts in `docs/ddi/runtime.md` 5.
- **TerminateProcess inside DirectDraw wedges DDRAW.DLL's other
  clients.** After two to four kills of a DX7 process inside
  CreateSurfaceEx the next DX7 or DirectDraw process stops inside
  DirectDraw for good (the HAL sees no entry), while a D3D8 process goes
  on; the HAL's part is right. Open: whether the runtime leaves its
  cross-process lock owned, and whether End Task of a hung game does the
  same. Closes when: `haltest kill` with End Task, and a look at
  DDRAW.DLL's lock after a kill. Evidence: `docs/ddi/runtime.md` 10.
- **MTRR.VXD refuses write-combining** in the reference VM (BAR1,
  STATUS_NOT_SUPPORTED c00000bb) and on the test PC for the VBE
  framebuffer in BAR3 (c0000001), though it takes BAR1 on the test PC;
  the VxD falls back to PAT. Why is not understood (QEMU's CPU model,
  the MTRR count, the range). Closes when: explained from MTRR.VXD's
  code or the MTRR state, or dropped. Evidence: `docs/hw/card.md`
  "BAR1 write-combining", "Not understood"; `docs/ddi/runtime.md` 13.

## Applications

- **GL 1.4 paths no picture has shown**: Jedi Knight II's and Soldier
  of Fortune II's snow (point parameters; `r_we snow init 1000 outside`
  draws nothing on `demo_col3`, and the Jedi Knight II demo's map has
  none), Unreal Tournament's and Deus Ex's fogged meshes through the
  colour sum, Tribes 2's fogged buildings through the fog coordinate
  (its fly-in shows only terrain), IL-2's specular through the secondary
  colour. Each program takes the path (its log or the entries it asks
  for). Closes when: a map or scene with the feature is captured and
  judged in `docs/compat.md`. Evidence: `docs/compat.md` "The OpenGL
  programs at GL 1.4.0".
- **3DMark2000**: its CPU test reports that it cannot run (the message
  not read; the guest CPU has SSE); the two Image Quality tests and runs
  at 32 bpp or another resolution are not run. Closes when: one run
  reads the CPU test's message and runs the IQ tests, in
  `docs/compat.md` "3DMark2000 v1.1".
- **The UT2003 demo's drops in play** (Direct3D) were seen by hand
  (2026-11-07), not measured; the benchmarks run smoothly. Needs hands
  on the keyboard. Closes when: a played match with the HAL's flip
  statistics is in `docs/compat.md` "Unreal Tournament 2003 demo
  (v2206)".
- **The UT2003 demo's timer calibration** came out eight times too high
  once (25759 MHz, 2026-11-15), which made that Direct3D botmatch figure
  unusable; why is not known (the VM's clocks?). Closes when: it recurs
  and is traced, or is dropped after more clean runs. Evidence:
  `docs/compat.md` "Unreal Tournament 2003 demo 2206 with its OpenGL
  renderer in the VM".
- **The UT2003 demo's OpenGL renderer, not run**: the menus, other maps,
  a window, a 16-bpp desktop, detail settings other than the reference
  ini (the benchmarks and a ten-minute match have run). Closes when: run once and
  recorded in `docs/compat.md`.
- **Unreal Tournament's OpenGL renderer, not looked at**: what
  `LODBias` and `MaxAnisotropy` change in the picture, the two renderers
  side by side by eye, the editor (several viewports sharing textures);
  and why a loop of the intro takes longer with OpenGL (74.3 s against
  68.3 s on the test PC, 76-79 s against 64-67 s in the VM) though the
  frame rates are level. Closes when: one session covers them, or they
  are dropped. Evidence: `docs/compat.md` "Unreal Tournament 436 with
  its OpenGL renderer in the VM", "The bare-metal runs on the test PC".
- **Unreal Tournament's dark lightmap frames under Direct3D.** With
  OpenGL the game uploads dark lightmaps for single frames (measured;
  gate 8.7 accepted it); whether its Direct3D renderer gets the same
  frames is not measured. Closes when: an upload log in the HAL's TEXBLT
  path over the fly-by tells. Evidence: `docs/compat.md` "Three drawing
  defects in Quake 2, Wolfenstein and Unreal Tournament".
- **No game has uploaded precompressed RGB DXT1 data**: Unreal
  Tournament and Deus Ex pass their DXT1 textures as
  `GL_COMPRESSED_RGB_S3TC_DXT1_EXT` (index 3 of a three-colour block
  opaque black: the plan's T1, measured with `gdxt` and the `s3tc`
  scenes), but the installed Unreal Tournament has no S3TC package (the
  second CD's textures) and Deus Ex's are paletted; Medal of Honor's demo
  has no `.dds` file. Only the UT2003 demo's RGBA DXT1/DXT3/DXT5 data has
  run. Closes when: Unreal Tournament's S3TC textures (or another
  program's RGB DXT1 data) run with `UseS3TC=True` and the picture is in
  `docs/compat.md` "S3TC in the OpenGL programs".
- **Multisample pixel formats in the programs, not run**: NeHe lesson
  46 full screen (it sets the mode twice) and on a 16-bpp desktop (no
  format has its colour 24 and alpha 8: its plain format is expected),
  Soldier of Fortune II at `r_ext_multisample` 2 and 8, at 16 bpp and
  beside the tab's FSAA (the format's samples should win, P-D3 of
  `docs/history/plans/msaa-plan.md`), a game's frame rate with a format's
  samples, the test PC (the VM's runs and gltest's `wgl` and `msaa:N`
  cases at 32 and 16 bpp have run). Closes when: run once and recorded
  in `docs/compat.md` "Multisample pixel formats in the OpenGL
  programs".
- **Quake 2 in a window on a 16-bpp desktop, and its window dragged by
  hand**, have not run (full screen at 16 bpp and gltest's window cases
  at 16 bpp have). Closes when: run once. Evidence: `docs/compat.md`
  "Quake 2 (the retail CD) and Quake III Arena 1.11".
- **SDK samples not judged in full**: MFCTex's preset texture-stage
  effects (combo box), BumpEarth's device rebuild now that L6V5U5 is
  offered (Alt-Enter once; the sample's own bug otherwise), VolumeFog
  against a reference, Cull's second view, MFCPixelShader's shaders 1-5.
  Closes when: each is driven once and judged. Evidence:
  `docs/compat.md` "DirectX 7.0a SDK: Direct3D samples and tutorials",
  "DirectX 8.1 SDK: Direct3D samples".
- **Motorhead after a kill.** A killed game (End Task, a terminate)
  leaves the desktop at the game's mode, and the next start of the game
  hangs; quitting through its menus is clean. Whether the hang is the
  game's or DirectDraw's state after the kill (the item "TerminateProcess
  inside DirectDraw" under "Windows runtime") is not looked at. Closes
  when: the hang is traced (the log of the second start) and fixed or
  recorded as the runtime's. Evidence: `docs/compat.md` "Motorhead";
  `RELEASE-NOTES.md` "Known issues".
- **The DX8.1 SDK's `DxTex.exe` and `Moire.scr` are not recorded as
  run** (the two files of the SDK's `bin` directory beside the 34
  samples). Closes when: each is run once and recorded in
  `tests/sdk/README.md`, or dropped.
- **DOS games on the games disk**: Duke Nukem 3D is measured, Doom and
  Doom II are played by hand (`docs/compat.md`). Closes
  when: the others are tried in a full-screen DOS box and recorded in
  `docs/compat.md`, or dropped.

## Tools, tests and environment

- **capshot.py's plane swap misfires on dark-blue frames**: Jedi Knight
  II's menu comes out green and magenta (border 128, 0, 128) while the
  device's own frame (capd's `latest.jpg`, `--raw`) is right; the
  dark-blue false colours of `docs/hw/display.md` "The capture device"
  (2026-11-08) may be the same misfire. Closes when: the swap is decided
  by something a dark-blue picture cannot fool (or dropped, if the
  colours always arrive right since the EDID is seen at POST) and the
  0x000060 test frame is taken again with `--raw`. Evidence:
  `docs/compat.md` "Demos and the NeHe lessons in the VM: first runs";
  `docs/environment.md` 5.14.
- **The ICD's census and test switches are not built**: `GlCensus` (log
  every name asked of DrvGetProcAddress, every entry at its first call,
  unknown enums, the pixel format, call counts), `GlExtOff` (hide named
  extensions to test a game's fallbacks) and a `GLSEH=1` build with
  framed gl* entries. Until then what a game calls is inferred from its
  strings and the stub lines (Wolfenstein's fog judged by screenshots;
  the UT2003 renderer's binding of glDrawRangeElements with
  `GL_EXT_bgra`). Closes when: the switches exist and a census run per
  game is in `docs/compat.md`. Evidence: `gl/design.md` 8.
- **nvagent's `wait` hangs while a full-screen game runs**: `nvremote
  --timeout 60 wait PID --timeout 40` on Jedi Knight II and Elite Force
  returned neither after 40 nor after 60 s (killed after eight minutes),
  and the agent answered no `ping` meanwhile; QEMU's keys still reached
  the game (2026-11-23). Closes when: traced in the nvagent repository,
  or `wait` returns at its timeout with the agent answering other
  commands. Evidence: `tests/games.md` (the OpenGL demos' `quit`).
- **No tool sets the desktop mode.** Unreal Tournament's OpenGL
  renderer sets no depth and the game puts the registry's mode back at
  start, so its 16-bpp runs needed a one-off (ChangeDisplaySettings with
  CDS_UPDATEREGISTRY). Closes when: `nvset` or a small `tools/win98`
  tool sets and restores it.
- **`nv50tool native-set --scale2` is never read**: the argument parser
  matches `--scale2` first for `disp-set` (`disp_scale2`), so the later
  `--scale1`/`--scale2` branch never sets `pol_scale2` and `native-set
  --scale2 m` keeps the default (`tools/linux/nv50tool.c`). Closes when:
  `--scale2` is handled per command and `native-set --scale2 full` shows
  in the MODE_SET log line.
- **PBUS MMIO read faults in nv50tool's dump ranges** (0x1100 bit 3):
  only a rate-limited sample under nouveau is known, all in PFB
  0x100000-0x100fff. Over VFIO nobody acks, so reading 0x9084 after
  each register gives the full set; then `nv50tool dump` skips the holes
  or reads and acks them (as nouveau's bus/nv50.c:68). Closes when: the
  set is in `docs/hw/card.md` "MMIO quirks" and the dump does one or the
  other.
- **`ddtest`'s frame limit by time fails under host load**: with the
  host at a load average of 4 to 5 (builds beside the VM) it counted
  112.1 flips a second against the 120 asked and reported a failure,
  and `gammatest` lost one info line ("the child left with 3"); on a
  quiet host both pass (2026-11-27). Closes when: the check allows for
  a guest that loses its time slices, or `docs/testing.md` says the
  gates want a quiet host. Evidence: `docs/compat.md` "The OpenGL
  programs at GL 1.4.0".
- **`ddtest flipat` counts an emulated chain as failures**: when the HAL
  refuses a chain (on the VBE path, as the cap intends) DirectDraw
  builds it in system memory and its flips never move the display
  start; `flipat` reports 3 failures where it should say "emulated".
  Closes when: the test says so. Evidence: `docs/hw/display.md`
  "Framebuffer placement".
- **`winupdate.sh` leaves `nv50gl.dll` out**: it stages four of the five
  driver files on a PC; the ICD goes by hand. Closes when:
  `gl32/nv50gl.dll` is in its FILES list and the check after the
  restart covers it. Evidence: `tools/remote/winupdate.sh`.
- **The kit's `BENCH\DISPPROBE.EXE` is not an 8.3 name**, which
  `install/baremetal.sh` promises (a FAT copy gets `DISPPR~1.EXE`).
  Closes when: the kit names it in 8.3 form (and `install/BAREMETAL.md`
  follows). Evidence: `install/baremetal.sh`.
- **The kit's fresh install, cases not run**: starting from Windows'
  "Standard PCI Graphics Adapter (VGA)" instead of VBEMP, a second
  install over a removed one (Windows then offers the copy in
  `INF\OTHER`), a colour depth change, and the first start at 640x480
  (the copy kept VBEMP's 1024x768). Closes when: each has run once in a
  VM copy. Evidence: `docs/testing.md` 3.4.
- **To verify: the 0.9.0 strings in a guest.** The tab's About box, the
  Version tab of the five driver files, dxdiag's driver version, the
  first log lines of each driver file, `GL_VERSION` in a game's
  console, the model name in the driver wizard, the INF copy's name in
  `INF\OTHER`, and the downgrade prompt of an INF install over the
  current build. Closes when: run in the VM or on the test PC and noted
  in `docs/testing.md`. Evidence: `RELEASE-NOTES.md`.
- **The video ROM shadow under KVM.** QEMU 10.2.1 stores the guest's
  writes into the read-only PAM range 0xC0000-0xCDFFF, so the VDD's
  blank fill destroys the VBIOS and `romguard.py` restores it. The QEMU
  report in `issues/` is a draft (the source reading is not checked
  against QEMU's tree). Closes when: QEMU honours the range under KVM
  and `romguard.py` goes. Evidence: `docs/environment.md` 5.7.
- **Crashes inside the VBIOS image, in the VM only.** After `VGATEST`
  returns to text mode in its window, its INT 10h AH=0Fh dies on an
  invalid instruction at C000:E570 (bytes that are data), and once a
  windowed `COMMAND.COM /C NVSET.EXE` after 12 full-screen round trips
  ended in "fatal exception 0D at C000:0000FFFF" (2026-11-15); the test
  PC finishes the same program. The ROM shadow is the suspect; tools in
  the VM avoid `COMMAND.COM`. Closes when: traced to the shadow (and
  gone with the item above), or reproduced on a PC. Evidence:
  `docs/environment.md` 5.7.
- **To verify: the option ROM stop at a VM start** (once, 2026-11-14;
  and KVM's "emulation failure at EIP 0xa0000" restarts before): most
  likely the iGPU's VGA memory decode, switched off at every start
  since. Closes when: no recurrence over a working week of VM starts,
  or a recurrence with the decode off. Evidence: `docs/environment.md`
  4.5.
- **Ring-3 writes to a COM port under QEMU.** Whether a ring-3
  program's writes to COM1's ports reach QEMU's serial file is not
  established (port 0xE9 does, and the VxD's ring-0 writes to COM1 do).
  Closes when: a Win16 or DOS test program's COM1 line appears in
  `$SERIAL`, or the question is dropped (no part logs that way).
  Evidence: `docs/environment.md` 5.9.
- **An SMB share for the guest.** Windows 98 needs SMB1 with
  LANMAN/NTLM, which current Samba disables and QEMU's built-in `smb=`
  cannot enable; the way is an smbd of our own (`server min protocol =
  NT1`, guest access) through `-netdev user,guestfwd=...`, plus the
  guest's network client. The gain is modest (the transfer disk, CD
  images and nvagent do the job). Closes when: the guest maps the share
  and sees a file `make deploy` put there, or the share is dropped from
  `run-win98.sh` and `deploy.sh`. Evidence: `docs/environment.md` 5.17.
- **The root helpers fix the reference host's addresses.**
  `nvlegacy-gpu-bind` and `nvlegacy-igpu-vgamem` hold the card's and the
  iGPU's PCI address in the file (by design, not the caller's), and
  `host-setup.sh` writes the card's address into the driverctl sudoers
  lines; another host edits three places. Closes when: `host-setup.sh`
  writes them from `vm.conf` at install time (roadmap item 3 needs it).
  Evidence: `docs/environment.md` 3.5; `docs/plans/8800gt.md`.
- **The HAL's imports are audited by DLL name only.** A deny list of
  the KERNEL32 exports that start with the 16-bit thunk pattern (`mov
  cl, n` / `jmp`) would make the "no Win16 lock in a callback" rule
  mechanical (a holder that thunks deadlocks against a waiter holding
  the Win16 lock until the 10 s takeover). Closes when: `check_imports`
  gains it. Evidence: `hal32/design.md` 3.
- **`install-display.sh`'s key sequence predates the GeForce tab**: it
  drives Display Properties blind to install a driver from an INF.
  Closes when: rechecked on a snapshot and fixed, or the script removed
  in favour of the manual steps. Evidence: `docs/tools.md`.
- **`nouveau-dump.sh` reads a fixed set of ranges**; the fan work's
  PNVIO and PTHERM ranges were added by hand. Closes when: the script
  takes extra ranges on its command line. Evidence: `docs/tools.md`.
- **`-D__MSVCRT_VERSION__=0x600`** would turn post-VC6 CRT calls into
  compile errors for the guest tools that import msvcrt (gdibench); the
  HAL and the ICD import none, and the current mingw-w64 defaults to
  0x600 already. Closes when: pinned in `tools/win98/Makefile`, or
  dropped because no tool needs it. Evidence: `docs/toolchain.md`.
- **To verify: the cost of a PIT read on a PC.** In the VM a ring-3
  `GetTickCount` costs about 14 us (two trapped PIT accesses); on a PC
  it should be about a microsecond. Closes when: measured on the test
  PC and in `docs/environment.md` 5.18.
- **To verify: capview after a re-plug.** Without capd, capview's
  reader ends when the capture device is re-plugged; the script then
  waits for the device and starts again, a path never seen run. Closes
  when: a re-plug with capview running (capd stopped) shows the window
  coming back. Evidence: `docs/environment.md` 5.14.
- Not understood (pointers): `docs/hw/card.md` "Not understood" (the
  garbled POST of card A with the iGPU first after a cold boot; a card
  nouveau never touched under vfio's bus reset after a power-off; D3hot,
  never observed, so the host keeps `vfio-pci.disable_idle_d3=1`).
