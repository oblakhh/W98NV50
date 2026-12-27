# Open points

Things we know about but haven't solved yet. If you'd like to help,
start here: each entry says what happens, what we already know, and
what would settle it. The first section holds what only the maintainer
can do: decisions, and tests with hands on a real PC. After it, each
part of the system has a section with its open work and its unanswered
questions. Limits we chose on purpose, such as the DirectX 8.1 level
and the boot clocks, are in TROUBLESHOOTING.md "Known limits" and in
[architecture.md](architecture.md) section 1 instead. The order of the
larger work is [roadmap.md](roadmap.md).

Open items live here and nowhere else. When you settle a point, move its
fact into the reference document the entry names, with the method and
the date, and delete the entry here, all in the same commit. That way
this page holds only what is open, and the fact is not lost. If it led
to a decision that matters later, give it a line in
[history.md](history.md) as well.

A few things help you read the entries. A title that starts with **To
verify** marks something we believe is done or harmless but have not
shown. The numbered runtime questions keep their numbers from
`docs/ddi/questions-settled.md`, since code cites them as "question 19".
Hardware behaviour that is seen but not explained stays in the "Not
understood" section of its `docs/hw/` document, and a "Not understood"
line in the part it concerns points there. Test procedures are in
`docs/testing.md`, and an entry here only points at them. The design the
entries refer to is `docs/architecture.md` and the code folders' `design.md`
files.

## Maintainer

Here is what only the maintainer can do: the decisions below, the
tests that need hands at the test PC or the reference host, and the
reading of the documents' sizes and rules at the end.

### Decisions

- **`ref/README.md` says `dumps/` holds "the VBIOS image"**. It holds
  none and has not held one, since no VBIOS goes into git
  (`docs/history.md` decision log 2026-10-30). It is settled when the
  maintainer corrects the sentence.
- **Upstream reports to file** (`issues/`, gitignored). These are bugs
  we found in other projects, written up for the maintainer to file.
  Ready: `envytools-rnndb-vga-cr-start-address-and-g80-head-stat`,
  `mesa-dlist-proxy-cube-map-compiled`,
  `mesa-interleavedarrays-secondary-fog`,
  `mesa-popattrib-color-sum-fog-source`,
  `mesa-popattrib-enable-bit-lights`, `nethid-i3-usb-unconfigured`,
  `nethid-win98-vm-first-test`, `openwatcom2-ox-mkfp-segment-dropped`,
  `rcagent-kill-system-processes`,
  `ubuntu-driverctl-files-installed-at-root`,
  `vmdisp9x-ow2-segname-text-fixup`,
  `win98-quickinstall-eltorito-seabios-div0`. Drafts:
  `mesa-bitmap-no-secondary-color`, `mesa-getintegerv-matrix-as-colour`,
  `mesa-getteximage-depth-transfer-and-index-crash`,
  `mesa-llvmpipe-multidraw-first-count-zero`,
  `mesa-texcompress-s3tc-encoder-typos`,
  `nouveau-therm-fan-trip-overflow`, `qemu-pam-readonly-kvm`,
  `vmdisp9x-vesamini-shutdown-hang-g92`,
  `vmhal9x-dx5-texblend-decalalpha-texturemin`. Each one is settled when
  it is filed or dropped.
- **Golden images.** The design planned comparisons against Windows XP
  with NVIDIA's driver on the same card (`tests/golden/`, judged by
  `tools/capture/compare.py`), and none exists. The gates are judged by
  the test programs' own references and by eye (`docs/testing.md` 5).
  Wine's ddraw and d3d8 suites are the other outside reference. They
  need Unicode stubs or a separate KernelEx image (`docs/environment.md`
  5.21), and their cases are ported into d3dtest and d3d8test instead
  (`docs/software.md` "Wine's test suites"). It is settled when the
  maintainer takes the XP captures, or drops the plan and `compare.py`.
- **The live design document on claude.ai** is a snapshot of the old
  design document, which is archived as `docs/history/DESIGN-2026-11.md`
  (`docs/history/design-overturned-2026-12-13.md`). It can be refreshed from
  `docs/architecture.md` at milestones, or retired with a pointer to the
  repository. It is settled when the maintainer has chosen one.
- **The game list.** The DX6/7 and DX8 titles beyond the ones on record
  (`GAMES.md`, `tests/games.md`) are not chosen. Users'
  reports may choose them. It is settled when the titles are
  named in `tests/games.md` and are on the games disk.

- **What confirms a card.** CONTRIBUTING.md "Add a graphics card"
  proposes the bar a tester's run must meet before an ID moves from
  `TRY\NV50TRY.INF` to `NV50.INF`. It is settled when the maintainer
  has accepted or changed it there.

### Hands-on tests

You find the procedures for the display tests in `docs/testing.md` 3.5
"Hands-on display tests on a PC".

- **Rescan with real screens on the test PC.** Steps 1 and 2 of
  testing.md 3.5 "Screens plugged in while Windows runs" pass with the
  capture device as the second screen (2026-12-05). The rescan itself is
  described in `core/disp/design.md` 14. Two steps are left: step 3 (the
  screens swapped, the primary moved) and step 4 (an analog screen
  through the DVI-I-to-VGA adapter, found, and pulled while it shows the
  desktop). Step 4 needs an analog screen at the test PC. It is settled
  when both results are in `docs/hw/display.md` "Outputs and
  connectors".
- **Plain DOS against the DOS box.** The DOS-box figures (pacing, the
  white band of phase f, the 33 ms flips of phases p and n, frames from
  a wrong start) exist under Windows only. `VBEPACE 20 vtpnf` and `vf`,
  run from the DOS start-up entry, would tell which of them are the DOS
  box's and which the machine's, Duke Nukem 3D's 14 % of two-frame
  pictures among them. A probe for system-management interrupts belongs
  to the same run. The procedure is testing.md 3.5 "Plain DOS against
  the DOS box". It is settled when the figures are in
  `docs/hw/display.md` "Release and DOS boxes" and `docs/software.md`
  "Duke Nukem 3D in a full-screen DOS box".
- **Windows after a write-combined DOS box.** Steps 1-3 of testing.md
  3.5 "The DOS box with the mini-VDD and write-combining" ran on the
  test PC (2026-11-19). Step 4 checks that the desktop, a Direct3D game
  and a windowed DOS box behave unchanged, and its result is not
  reported. It is settled when step 4 is confirmed, or when the
  regression it finds gets its entry under "VxD and DOS boxes".
- **Tearing of the OpenGL swap** has not been looked at. With the wait
  the copy goes into the blank, and without it the copy lands anywhere,
  but no test sees either. `gldemo` draws a bar that crosses the picture
  once a second, for your eyes or the webcam. It is settled when someone
  has looked at it once with vsync on and once with it off, and the
  result is in `gl/design.md` 6.
- **The kit guide's unchecked points (question 34).** Three things are
  not checked on the test PC: whether nv50core.vxd loads and logs while
  Windows runs vga.drv after `VGAMODE.REG` (it does in the reference VM,
  `docs/ddi/runtime.md` section 12), whether `VGAMODE.BAT`'s real-mode
  REGEDIT import works from "Command prompt only", and whether choosing
  the card as the first display (PEG) switches the onboard graphics off
  by itself. The question is `docs/ddi/questions-settled.md` 34. It is
  settled when each is checked and `INSTALL.md` sections 2 and 8 and
  `TROUBLESHOOTING.md` state the result.
- **The null-modem log.** `LOGCOM1.REG` (`LogTo` 7) sends the log to
  COM1 at 115200 8N1 (`TROUBLESHOOTING.md` "The log on a serial cable", `docs/environment.md` 6).
  Nobody has tried it. The test PC needs a serial port, and whether its
  board has a COM header is not recorded. The host needs a USB-to-serial
  adapter and a null-modem cable. It is settled when a boot's log
  arrives on the host.
- **The VM after a power-off of the reference host.** With "Init
  Display First: IGP" and the iGPU's VGA memory decode switched off at
  every VM start, the picture is clean after warm boots
  (`docs/environment.md` 2, 5.7). After a cold boot, card A once gave a
  garbled dither (2026-11-06), before the decode was known
  (`docs/hw/gts250.md` "Not understood"). It is settled when a VM start
  after a full power-off shows a clean POST, start-up menu and desktop.

## GPU core

- **System-memory buffers must be physically contiguous.**
  `os_pinned_alloc` asks `_PageAllocate` for PAGECONTIG, because the
  core maps only contiguous system memory (`vxd/design.md` 13). A large
  system-memory buffer can therefore fail on a fragmented heap, though
  no failure is on record. It is settled when the core maps page lists,
  or when the largest allocation the clients make is shown to succeed
  every time.
- **Fence waits poll.** No client waits in FENCE_WAIT. nv50.drv, the HAL
  and the OpenGL ICD poll their channel's counter on the control page
  themselves. The HAL's and the ICD's threads do it in ring 3, where
  Windows preempts them. All three call FENCE_WAIT only after 2 s, with
  50 ms, for the core's hang dump. Its ring-0 spin (a short spin, then
  100 us steps) therefore runs at most 50 ms, and only on a GPU that is
  already hung ([decision log](history.md#2026-12-03-fence-polls),
  `core/design.md` 7, `vxd/design.md` 3, `gl/design.md` 3). What is open
  is the CPU time the polling takes while the GPU works, which a wait
  that sleeps on the card's interrupt would give back. It is settled
  when a performance pass measures that time, and the waits then sleep
  on a semaphore the ISR signals or the cost is shown not to matter.
- **Card B's fan tachometer** (GPIO 7, FAN_TACH) is not read, so
  THERM_GET reports no RPM, and neither `nv50tool therm` nor the
  GeForce tab can show it. Card A has no tachometer GPIO at all
  (`docs/hw/gts250.md` "The two boards"). It is settled when THERM_GET
  reports the RPM on boards that have the GPIO and `nv50tool therm` and
  the page show it, or when we decide to leave it out.
- **The 8800 GT's fan controller is only read from Linux.** The ADT7473
  runs that card's fan by itself (`docs/hw/8800gt.md` "The 8800 GT's fan
  controller"), so THERM_GET reports the temperature there and no fan
  duty or speed, and the GeForce tab has no fan to show. The VxD
  already links the I2C code (`core/disp/i2c.c`) and the
  external-device table's parser (`core/bios/tables.c`, unused there).
  Reading the chip in the VxD needs `core/adt7473.c` linked into it, a
  caller that finds the chip through that table as `nv50tool fanctl`
  does, and a place in THERM_GET for a fan that is reported but not
  driven. It is settled when THERM_GET and the page show that
  fan's duty and speed, or when we decide the temperature is enough.
- **The ADT7473 before any POST** was not read: the registers of a chip
  nobody has programmed (PWM1's mode above all), on a host that has
  just been switched on. It is settled when `nv50tool fanctl` has run
  on the cold card and `nv50tool fanctl vbios` has quieted it there,
  and `docs/hw/8800gt.md` has both.
- **Not seen on a card: a rise of the fan in trip mode, and the XFX
  GeForce GTS 250's DCB fixup.** Both are built from public images and
  nouveau's code.
  - Trip mode (`docs/hw/basics.md` "Thermal and fan") runs the fan of the
    GeForce 9800 GT, which stayed at its minimum, below its first point
    at 70 C, in every test (`docs/hw/9800gt.md` "Fan and temperature").
    It is settled when a log's `therm:` lines follow the points up and
    down while a game heats the card.
  - The DCB fixup (`docs/hw/display.md` "Outputs and connectors")
    repairs the DCB of the XFX GTS 250 with subsystem 1682:2605. On
    that board the native path drives the DVI-I, the HDMI and the VGA
    connector as ports 1 to 3. It is settled by a report from such a board
    (`NV50INFO.ZIP` and the driver's log, `INSTALL.md` section 10) that
    shows the repaired table and a picture on each connector a screen is
    on.
- **The init-script interpreter shifts by a count the image gives.**
  `init_shift` (COPY), `init_io_restrict_prog` and `init_xlat` in
  `core/bios/init.c` shift by a byte of the script, as nouveau's do. A
  count of 32 or more is undefined in C. The sanitizer build of
  `nv50tool bios-info` flags it on mutated images, never on the three
  real ones (2026-12-14). The x86 CPU masks the count and no memory is
  touched, but NV50INFO and `check --rom` walk images nobody has vetted.
  It is settled when the three shifts bound their count, with the
  golden traces unchanged, or when we decide that the CPU's behaviour
  is enough.
- Not understood (pointers): the 0x32ec run-list "pending" bit and
  PFIFO's TLB on a channel switch (`docs/hw/bringup.md`). IB entry bit
  63 (`docs/hw/registers.md`). CB_DATA's order against the draw before
  it, the ROP's float-to-8-bit rounding, what the ROP stores for X24,
  the compression enables and kinds 0x78 at MS1/MS2, COVERAGE_LUT, the
  render-target fault after about 2 s of uninterrupted work on Linux,
  and the untried CSAA, ZCULL and RT_PITCH_WITH_MSAA (`docs/hw/3d.md`),
  each with the probe that would settle it.

## Display

- **To verify: the three-port core on the other cards.** Step S5 of
  `docs/history/plans/third-connector.md`. It is settled when the GTS 250 and
  the 8800 GT pass the gates and `make hw-test` with it.
- **The capture device on HDMI stays dark in a full-screen DOS box**
  when a second screen is on, though its SOR is on head 0 after the
  VBIOS's mode set (the 9800 GT in the VM, 2026-12-26):

  | Screens, the first the primary | Head 0 | HDMI's SOR (0x610b78) | HDMI |
  | --- | --- | --- | --- |
  | DVI, HDMI | 800x525 | `00002101` | dark |
  | HDMI, DVI | 800x525 | `00000101` | picture |
  | VGA, HDMI | 900x449 (720x400 at 70 Hz) | `00003101` | dark |
  | HDMI, VGA | 900x449 | `00000101` | dark |

  Bits 12 and 13 are the sync polarities, and the VBIOS sets them for
  one output only: the other keeps the desktop's. So the device may
  refuse the mixed pair of the first row and the 70 Hz of the last two.
  Neither is proven. It is settled when the second output leaves for the
  VBIOS with polarities the device takes and shows the DOS box beside a
  DVI screen, or when that turns out not to be the cause.
- **The PDISPLAY reset is not on the recovery ladder.** The reset,
  followed by the VBIOS's display scripts (34 writes, all inside
  PDISPLAY, no memory or clock init), brings the picture back from a
  channel that is busy for good (E5), the state that give-up C ends in
  (`docs/hw/display.md` "Recovering a wedged engine",
  `core/disp/design.md` 16). A rung 3 built from it needs a plan of its
  own, since the reset stops the VPLLs under a running raster while
  Windows runs on. It is settled when such a rung is built and tested,
  or decided against.
- **To verify: the refresh nobody chose.** An analog secondary and
  Display Properties' "Optimal" get the preferred timing's rate, or the
  highest rate at or below it (`optimal_hz`, unit-tested). No run on a
  real screen is recorded. We expect an analog LCD as the secondary to
  run at 60 Hz. It is settled when one run per kind of screen is in
  `docs/hw/display.md` "The display policy, as verified on the card".
- **To verify: flip pacing with the second screen on.** A two-head
  UPDATE completes after the later of the two heads' blanks, so flips
  may follow the slower screen. It is settled when `ddtest vsync` and
  `rate`, run with the second screen at another refresh, are recorded
  in `docs/hw/display.md` "Flip pacing measured".
- Not understood (pointer): `docs/hw/display.md` "Not understood" (bit
  25 of 0x610200, what 4F02h checks, the 640x480 of a DOS box after the
  driver, USEVM, the TMDS diff's bits, head 0's latch during a two-head
  UPDATE and the UPDATE queue's depth, the HIRES LUT's indexing, VGA DAC
  writes in direct-colour VBE modes, the dead BAR page tables after a
  POST, the capture device's YCbCr).

## VxD and DOS boxes

- **OpenGL across a DOS-box switch on the VBE path.** On the native path
  `tools/vm/gl-dosbox.sh` and `gltest swap` pass with the mini-VDD's
  report. On the VBE path (`NativeDisplay=0`) the return shows the
  desktop's top-left part (`drv16/design.md` 4), and gldemo passes its
  19 checks across three switches. The run logs `CACHE_ERROR - ch 127`
  lines when a GL channel starts, though, and `gltest swap:mode` at boot
  logs them too, without a DOS box. After those runs a new GL channel's
  first fence did not pass, so `wglCreateContext` failed in seven of
  `gltest swap`'s cases (the reference VM, card B, 2026-12-03). What
  OPENGL32.DLL and the ICD do around the switch is in
  `docs/ddi/runtime.md` 15a. It is settled when both pass in the
  reference VM with `NativeDisplay=0`.
- **Where a scaled raster takes the display start.** The mini-VDD's
  commit avoids the two lines before the picture's height, measured for
  unscaled rasters only. The test PC shows its DOS box's 800x600 scaled
  into 640x480. Since the commit goes through the CRTC mirror, no wrong
  frame is seen. It is settled when `DosFlipTest` finds the line on the
  test PC's screen (testing.md 3.5) and `docs/hw/display.md` "Display
  start (VGA CRTC)" records it.
- **Duke Nukem 3D has wrong colours after the second return from the
  desktop.** At 800x600 the first Alt+Tab and return is right. From the
  second on the picture is right and its palette is not, until the game's
  menu sets the palette again. The same false colours come with and
  without the shadow framebuffer (the VM, 2026-12-27). The VDD's save
  and restore of the DAC around the driver's own is the place to look,
  first whether the 6- or 8-bit width of the DAC is the same at both. It
  is settled when three returns in a row are right, in the VM and on the
  test PC.
- **Duke Nukem 3D can freeze after a switch to the desktop.** On the
  test PC at 800x600 it hangs on the return after the Windows key. More
  Alt+Enter brings it back, but only its menu, and New Game then freezes
  it. It is the same with the shadow framebuffer on and off, with sound
  and without (2026-12-27). Closing the DOS box and starting the game
  again helps. The VM does not show it: after six returns with the
  shadow and three without, the game flips and its 120 Hz clock runs. So
  it is open whether the driver has a part in it. It is settled when the
  test PC shows it with `MiniVDD` 0 as well, or does not.
- **To verify: the shadow framebuffer beyond the Build engine.** It is
  on by default (`vxd/design.md` section 11), and on the test PC only
  Duke Nukem 3D, Blood and Shadow Warrior have run with it. It is
  settled when these have passed there:
  - `VBEPACE 10 vmrdx` and its phases `a b 2 k`, all of them passed in
    the VM.
  - A game that draws into the picture on show without flips (it may
    tear), one that flips through INT 10h 4F07h, and one in a
    high-colour mode. Each goes into `docs/software.md`.
  - A DirectDraw program in the background while a DOS game starts: its
    video memory from 256 KB to 8 MB is zeroed. In the VM the DirectX
    sample Water came back right.
- **Not known about the shadow framebuffer**: whether a program can run
  between the VBIOS's mode set and the first function 47, whether
  anything but the CPU changes the accessed bits of its page-table
  entries, and what a second `_MapPhysToLinear` of a range that reaches
  outside the window does (`docs/history/plans/shadowfb-plan.md` 3.4,
  8.3). Nothing seen depends on them. It is settled when a log shows one
  of them happen, or a test that provokes it does not.
- **Log lines that pass 254 characters.** The VxD's `os_log` cuts a
  line at 254 characters (`vxd/design.md` 8). Three lines lose their
  end: in `vxd/minivdd.c` the two lines of flip statistics ("starts
  written with the raster ..." and "the starts by value ..."), and in
  `core/disp/native.c` the "mode ... up" line when it ends with "AFTER A
  FAILED FIRST ATTEMPT". The others stay within the bound in every log
  measured (2026-12-22). Test scripts and documents look for some of them
  by their start, so a split keeps the start. It is settled when the
  three are split or shortened.

## GDI driver

- **CPU drawing right after GPU drawing is slower for a while** (95-103
  ms against 77 ms in gdibench, `docs/hw/2d.md` "Not understood"). One
  hypothesis is the MMU or its TLB, and it is untested. It is settled
  when the cause is measured, or when it does not reproduce on the test
  PC.
- **18-20 us of CPU per back-to-back small GPU operation** (10 us with
  the GPU idle). It is not the fence and not the surface setup. What is
  left is the kick, the BAR1 writes or the GPU (`docs/hw/2d.md` "Not
  understood", `docs/hw/bringup.md` "Not understood"). It is settled
  when a profile attributes the time.
- **GDI and DirectDraw channels are ordered only by fence waits**: a HAL
  blit that touches the primary waits for GDI's fence and its own
  (`drv16/design.md` 3, `hal32/design.md` 6). An asynchronous primary
  would need a lock that nv50.drv and the HAL share. It is settled when
  a measurement asks for the lock, or when the fence waits are declared
  enough.
- Not understood (pointer): PGRAPH DATA_ERROR 0x38 after a depth change
  is avoided, not explained (`docs/hw/2d.md`).

## DirectDraw and Direct3D

- **One wrong pixel now and then on the 9800 GT.** `d3d8test video`
  reads one pixel of 60 frames wrong in 5 of 61 runs in the VM, four
  times at 4x and once without multisampling, 0.13.0 the same. Each case
  is one flipped bit, four of them at x mod 8 = 7, y mod 8 = 3, so this
  board's memory is the suspect: the GTS 250 in the test PC has none in
  200 runs. It is settled when the 9800 GT shows it in the test PC too,
  or another card in the VM does not.
- **A Lock of a back buffer that is still on screen** under vsync off
  shows the buffer half written, where the Lock does not go to the shadow
  (`hal32/design.md` section 13): in a DirectDraw game without Direct3D,
  whose surfaces have none, and with antialiasing. Under latest wins the
  back buffer may stay on screen until the take point or be the start
  written and not taken yet (section 7). A card of 1999 flipped at once,
  so its back buffer was off screen. No game is known to show it. It is
  settled when such a Lock waits for the take or gets memory of its own.
- **Direct3D features not offered until a game needs them:**
  COLORKEYBLENDENABLE (keyed texels are discarded as they are without
  it, which is logged, and keys on bump and DXT textures are ignored),
  vertex blending (`wMaxVertexBlendMatrices` 0, blend weights and
  tweening refused), range fog, edge antialiasing
  (D3DRENDERSTATE_ANTIALIAS is ignored), and D3DRS_WRAP0-7 and
  WRAPU/V. The G92 has no cylindrical interpolation, so wrapping would
  take per-triangle coordinate fixes. The details are in
  `hal32/design.md` 24, 25 and `shader/frontend/design.md` 8. Each
  feature is settled when a game of the list needs it and a d3dtest or
  d3d8test scene backs its cap (rule 1).
- **ZBIAS before DX7 has no slope term: a pre-DX7 game on a 24- or
  32-bit Z buffer is not judged.** Pre-DX7 contexts draw ZBIAS as n
  steps of the Z format with factor 0, DX7 and DX8 contexts add the
  slope factor -n (`hal32/design.md` 14). Motorhead needs factor 0, and
  pre-DX7 games mostly take 16-bit Z from the device description, where
  one step is far above the depth's rounding. Not known: whether a DX5
  or DX6 game that takes a 24- or 32-bit Z buffer from DirectDraw's list
  shows z-fighting on a decal with ZBIAS 1 or 2 on a sloped surface,
  where one step is 2^-24 and drawn depths lie within 2 x 2^-24 of their
  plane (`docs/hw/3d.md` "Depth and stencil"). If one does, the remedy
  to try first is a larger step on 24- and 32-bit buffers for these
  contexts, with d3dtest's legacy ZBIAS scenes changed to match. It is
  settled when such a game is seen, or when the pre-DX7 games of
  `docs/software.md` are known to use 16-bit Z or no ZBIAS.
- **Lines follow the hardware's (GL) rules**: D3D's last pixel and its
  choice of row differ in 11 pixels of d3dtest's line scene, a known gap
  the test reports. It is settled when the HAL emulates D3D's line rules
  (by quads, for instance), or when a game is seen to need it.
- **The dither runs before blending**, in the pixel program, while
  hardware dithers the blend's result. A blended draw therefore dithers
  its source only (`hal32/design.md` 24 "Dither"). It is settled when a
  game shows banding from it, or when it is dropped as a design limit.
- **Every kick ends with REF_CNT, which drains the GPU**: a bubble per
  DrawPrimitives2 call, and 258 kicks a frame in one 3DMark2001 test
  (`hal32/design.md` 27). A 3D QUERY_GET release fence would not drain,
  but whether it lands only after the 2D-engine copies before it is not
  measured (`docs/hw/bringup.md` "Not understood"). It is settled when
  the order is measured on the card (a large 2D copy, then QUERY_GET,
  and the destination's last line read when the query lands) and, if it
  holds, the kicks are switched to QUERY_GET.
- **No performance pass.** Render-target shadows are copied to the
  linear surface on every Flip, Lock and Blt. DXT rows under 64 bytes
  and system-to-video blits go through the CPU. Textures have no fence
  of their own. The 256 KB pushbuffer makes the CPU wait up to 17 times
  a frame in 3DMark2001's Lobby. These costs are in `hal32/design.md`
  26, 27. It is settled when a profile of the game list shows which of
  them matter and those change, or when they are judged not worth it.
- **The 16-bit Z lock's remaining cost** in Motorhead at 1600x1200 was
  4.07 ms a lock on a Z32_FLOAT buffer, and the game ran at 142 fps, or
  280 with the lock refused (`docs/software.md` "Motorhead"). The lock's
  time went to the wait for the frame's draws (about 2 ms), the
  conversion pass on the card (0.64 ms) and the copy (1.34 ms at 2.9
  GB/s), serialised in PGRAPH (`hal32/design.md` 14). Motorhead's
  buffer is now the scaled 24-bit one, whose lock the CPU converts
  (`zconv24_to16`), and its lock time and frame rate on it are not
  measured. It looks right and runs well on the test PC. A conversion
  pass on the card for the 24-bit buffer, a VRAM twin read through BAR1
  for short locks, and the write-back's comparison (0.7 ms of CPU) on
  the card are not tried. It is settled when Motorhead's lock on the
  24-bit buffer is measured and these are tried, or dropped.
- **Only 16-bit Z buffers can be locked**: 24/32-bit, stencil and
  multisampled ones answer DDERR_CANTLOCKSURFACE, which is logged. The
  Direct3D device description offers 16 bits only, so DX3 to DX6 games
  that take their depth from it get a lockable one, the Shadows of the
  Empire demo among them (`hal32/design.md` 14). It is settled when a
  game is seen that takes a 24- or 32-bit format from the ZPixelFormats
  list and locks it, and the twin is extended to it.
- **Z compression at 1x and 2x** (kinds 0x40/0x41/0x60/0x61) is 1.4-2.1x
  faster at 1x with tags on the card, and is not run for correctness
  (`docs/hw/3d.md` "Depth"). The HAL's 1x Z buffer is the application's
  CPU-mapped surface, so compression would need a GPU-only Z with
  copies on Lock. Z32_S8_X24 DOUBLE traps. It is settled when
  `shader-gpu comp zeta` passes at 1x and 2x and the HAL allocates such
  a Z, or when the entry is dropped.
- **FSAA follow-ups** (`hal32/design.md` 15): one shared 8x intermediate
  instead of one per shadow (12 MB at 1024x768x32 per chain), forcing
  also on an application's offscreen DDSCAPS_3DDEVICE target of the
  display's size (windowed games), a Z companion's contents across 1x
  and MS binds (the depth is undefined if a game interleaves
  render-to-texture and the back buffer with one Z and no clear, which
  is logged once a surface), and a setting change that applies at the
  next chain. CSAA is out of scope. Each follow-up is settled when it is
  done or dropped.
- **No guard band: the runtime clips at the screen's pixel centres.**
  This is a known limit, not planned (decided 2026-12-03), and
  TROUBLESHOOTING.md lists it under "Known limits". With software vertex
  processing the runtime clips every primitive, pre-transformed ones
  included, at D3D's clip volume, whose x and y planes run through the
  centres of the screen's first row and column. It does so because the
  HAL offers no guard band (`hal32/d3d/init.c` `extcaps`). Under FSAA
  those pixels then keep only the samples below and right of their
  centres. `d3d8test fsaa`'s edge scene on such a device at a forced 4x
  has 167 of 16384 pixels off (an info line, VM, card B, 2026-12-03),
  where hardware vertex processing has none (`hal32/design.md` 15).
  Under the HAL's clip setting the hardware covers every sample with
  vertices up to 1e6 pixels out (`docs/hw/3d.md` "Rasterisation and
  interpolation", VIEW_VOLUME_CLIP_CTRL), so a guard band (Wine offers
  -32768 to 32768) would let the runtime pass such primitives on. Which
  other runtime paths clip, DX7's HAL device with untransformed vertices
  among them, is not measured. It is settled when the HAL offers a guard
  band, the scene is judged and passes on a software-vertex-processing
  device and d3dtest's clipping scenes still pass, or when it is
  dropped.
- **Fault answers no fault has exercised.** The runtime does not call
  Clear, Clear2 or SetRenderTarget, since every interface sends clears
  and targets as tokens (`docs/ddi/runtime.md` 10). Their fault frames
  are therefore untested. DriverInit's and DllMain's frames are covered
  by the gates passing with them, not by an injected fault
  (`hal32/design.md` 4). It is settled when a runtime path that calls
  them is found and `haltest fault arm` drives it. If none is found, it
  stays a known limit.
- **3DMark2001 SE scores 0.2 % lower with the fault frame** (four pairs
  of runs, both orders, -0.14 to -0.27 %, `docs/software.md` "3DMark2001
  SE"). That is a hundred times the frame's measured cost of 4.2 ns an
  entry at about a million entries a run (`hal32/design.md` 4), and
  inside the 0.5 % criterion. The cause is not known. Stack depth,
  alignment or `hal_call`'s extra call level may explain it. It is
  settled when the HAL's profile on a pair of runs, or a variant of
  `hal_call` inlined into the wrappers, explains it.
- **To verify: a stack overflow inside the HAL** is not tested. We do
  not know whether Windows 98 dispatches it to the fault frame at all
  (`hal32/design.md` 4). It is settled when a `sehtest` case shows it.
- **GDI drawing the shadow's check does not see**: drawing that goes to
  the DIB engine without nv50.drv's BitBlt and ExtTextOut (Output,
  StretchBlt, StretchDIBits, a stretched wallpaper) is not counted, so a
  render target's shadow may still be flipped over it
  (`hal32/design.md` 13). A desktop repaint counts through its icons,
  labels and taskbar. It is settled when a case is seen and nv50.drv
  counts those paths too.
- **The VBE path's flip chains stop at 16 MB**: a flip there moves the
  VGA CRTC start, which nothing has driven past 16 MB of VRAM. nv50.drv
  therefore hands the HAL only the window's first 16 MB, which holds two
  1600x1200x32 buffers, or three at 1280x1024x32 (`hal32/design.md` 7,
  `drv16/dd.c` `dd_fb_changed`). It is settled when a start beyond 16 MB
  is tried on the VBE path (`ddtest flipat`) and the cap follows the
  result, or when the VBE path is judged not worth it.
- **One display start pending at a time**: a third buffer does not
  queue a second flip (`hal32/design.md` 7). Queuing two starts needs
  the EVO UPDATE queue's depth measured first. Two further options
  exist: a GPU-side flip, with an EVO base channel per head acquiring a
  semaphore the render channel releases, or the VxD writing the queued
  start from the vblank interrupt. Neither is needed while the lead
  bound holds. A related case: under vsync off, a start that no later
  HAL call writes (an application's last flip before a static loading
  frame) stays pending, and `ddtest vsync` reports it as an info line.
  The VBE path could write it at once. It is settled when a game shows
  a frame of latency, a missed start or a stuck frame that matters, or
  when it is dropped.
- **To verify: CPU copies onto GDI's screen and the software cursor.**
  The HAL's system-to-video SRCCOPY with a clip list does not exclude
  the software cursor (`docs/hw/2d.md` "DirectDraw on the 2D engine
  (nv50hal.dll)"). The VBE path keeps the software cursor throughout,
  while the native path uses it only for a shape the hardware cursor
  declines (`drv16/design.md` 9). It is settled when someone tries it
  with the cursor over the destination on the VBE path, and fixes it if
  the cursor smears.
- **DirectDraw blits left to the emulation**: ROPs other than SRCCOPY,
  destination colour keys, key ranges, mirroring, and keyed blits from
  surfaces with alpha. NV50_2D's source keying matches DirectDraw's, as
  measured. These blits are correct, but they run on the CPU
  (`hal32/design.md` 6, `docs/hw/2d.md`). Each is settled when a game
  needs it and it moves to the 2D engine with a ddtest case.
- **Overlays are not offered**: DDOverlay says "no overlays", and
  Mosquito is not run (`hal32/design.md` 25). Whether the NV50 overlay
  channel scales YUV the way DirectDraw expects is not measured, and no
  game on record needs it. It is settled when a game needs overlays and
  the overlay channel is measured, or when overlays are declared out of
  scope.
- **To verify: the VBE path's VRAM budgets.** With the 16 MiB instance
  carve-out the arithmetic gives 240 / 702 MB on the VBE path
  (`docs/hw/bringup.md` "Instance memory and the VRAM heap"). The native
  path's 225 / 717 MB is read from a log, and the VBE path's is not. It
  is settled when someone reads the `VRAM budgets:` line of a
  `NativeDisplay=0` boot. The one on record is of a build with a 32 MiB
  carve-out and says 240 / 686 MB, as the arithmetic gives there.
- **Table fog of a DX5 game without a projection**: a DX3 context
  fogs pre-transformed vertices by w, a DX5 or DX6 context that sets no
  projection by z (`hal32/design.md` 24, "Table fog of execute
  buffers"). Shadows of the Empire shows that a DX3 game of 1997 means
  w. Whether a DX5 game of that time means w too is not known, since no
  DX5 game with table fog is on record. It is settled when one is run
  and its FOGTABLESTART and FOGTABLEEND are read in the HAL's
  first-fog log line.

## Shaders

- **The texture-register group rule rests on one A/B in the guest**:
  3DMark2001's Advanced Pixel Shader water has 0 faulty blocks with
  aligned texture blocks, against 18, under PsDebug 0x10 (2026-11-08).
  The rule is `shader/backend/nv50/design.md` 5, and what is not
  understood about it stands in `docs/hw/3d.md` "Not understood". Two
  runs are missing. PsDebug 0x30 (the old placement plus a wait after
  every fetch) is expected to show none. A `make hw-test` probe would
  put two fetches in flight that share a group, the second from a large
  texture at scattered coordinates, and count the pixels that hold the
  second fetch's coordinates. It is settled when that probe is in
  `shader-gpu assume`.
- **The fragment position input is checked on the card only at w = 1.**
  Table fog behind a vertex shader and the 16-bpp dither read it. Its z
  passes the `10_epilogue` fixtures, and x and y are confirmed through
  the dither's 4x4 pattern in the guest. The card runner
  (`shader/tests/gpu/gpu_stage.c`) skips the 13 fixture programs that
  read the position's x or y, or a 1/w other than 1
  (`shader/backend/nv50/design.md` 2). It is settled when the runner
  draws those fixtures at their w and position and they match the
  interpreter.
- **Backend encodings and paths without a measurement or a test**: the
  16-bit address wrap of relative constant reads beyond +-4096 (from
  isa.rst), Mesa's `exit` with predicate 0 (not emitted), `interp cent`
  (encoded per g80.c, not emitted either), and several colour outputs
  (laid out by `link.c`, produced by no front end). They are described
  in `shader/backend/nv50/design.md` 1, 4, 7. It is settled when a
  `shader-gpu assume` probe or a test covers each, or when the unused
  ones are removed.
- **32-bpp targets ignore DITHERENABLE** on the understanding that
  NVIDIA's drivers of the time dithered below 8 bits a channel only
  (`shader/frontend/design.md` 4, the key's `dither`). That
  understanding is not verified. It is settled when it is compared with
  a GeForce-era card or its documentation, or when a game shows banding
  at 32 bpp.
- **Six ps/vs 1.x interpretations have no Windows or reference result**:
  texbeml's clamped luminance, texcoord's w = 1, texkill in 1.0-1.3
  testing the coordinate, texm3x3spec/vspec without normalisation, ps/vs
  1.0 as 1.1, and texm3x2depth writing its register
  (`shader/ir/design.md` 14). Each is settled when it is compared with
  Windows (a DX8 reference rasterizer or a GeForce-era card), or when a
  game shows one wrong.
- **Fixed-function choices without a Windows result**: PREMODULATE as
  `a1 * texture(s+1)` (its cap stays unadvertised until checked), the
  undivided view position for lighting and texgen under a non-affine
  view matrix, the missing-texture rule for implicit readers, and the
  interpretations listed in the front end's design
  (`shader/frontend/design.md` 6, 7). Each is settled when it is
  compared with Windows output, or when Wine records one.
- **Flat shading, what is not covered**: flat lines and points under
  perspective have no scene (`basic/flat` draws them at w = 1). Vertex
  fog stays interpolated under D3DSHADE_FLAT, and the reference
  rasterizer's flat fog is not compared. The fixed-function pixel
  programs double when a program switches the shade model with
  otherwise equal state, through the key bit `flat`
  (`shader/backend/nv50/design.md` 2). It is settled when a scene
  covers flat lines and points under perspective and the fog question
  is compared.
- **Direct3D's table fog takes |z| or |w| per vertex**
  (`shader/frontend/ffvs.c` `gen_fog`, `shader/frontend/design.md` 5).
  A triangle that crosses z = 0 or w = 0 before the near plane cuts it
  gets the interpolation of the vertices' absolute values (Mesa issue
  15407), while OpenGL takes |z| per fragment. What the GeForce 8
  Windows drivers did is not known. Changing it changes Direct3D's
  programs, and with them test_ffkeys' digest. It is settled when a
  Direct3D game shows it, or when Windows output is compared.

## OpenGL

- **The ICD on a card the check refused** offers its pixel formats,
  and `wglCreateContext` fails with error 31, because the VxD answers
  `SCREEN_GET` while it refuses `CHAN_CREATE` (`docs/testing.md` 2.3,
  `RefuseCardTest` 1: `gltest pf` 3 failures). With no ICD format a
  program would get Windows' software OpenGL. It is settled when the ICD
  offers none on such a card, checked with `RefuseCardTest` 1 and
  `gltest pf`.
- **The ICD without SSE2**: nv50gl.dll is built for SSE2 like the HAL
  but has no CPUID check in its `DllMain` (`docs/toolchain.md` "SSE2"),
  so on a CPU without SSE2 an OpenGL program most likely faults at the
  ICD's first SSE instruction instead of getting a refusal. Not tried.
  It is settled when the ICD refuses to load as the HAL does, checked
  with `-cpu pentium3`.
- **Anisotropy on 3D textures**: a 3D texture is filtered isotropically,
  whatever the application or the tab's forced level asks, because no
  anisotropy is measured on THREE_D textures (`gl/design.md` 5). It is
  settled when a `gl-gpu` probe or scene shows what the TSC's anisotropy
  does on a THREE_D TIC, and gl/ follows it or the rule stays with the
  evidence.
- **glCopyTexSubImage3D goes through the CPU**: it takes the read-back
  path only, although the 2D engine can write a destination slice, as
  long as its source is layer 0 (`gl/design.md` 5, `docs/hw/3d.md` "3D
  textures"). It is settled when a program needs it faster, or when the
  blit path writes the slice.
- **The limits left until a program needs them**: what is refused and
  the limits left by demand (combine's operand limits, the lighting
  limits, one GL thread at a time, no application multisampling, the
  WGL extension strings) are each described in `gl/design.md` section
  12. They belong to the OpenGL ICD (`gl/README.md`). Each is
  settled when it is implemented with its `gl-gpu` scene and `gltest`
  case, or recorded as an accepted exception.
- **A 1D texture's mip level follows t**: a 1D texture samples a 2D
  texture of one row, and the hardware's level of detail counts a t that
  varies across the primitive (`gl/design.md` 12). It is settled when t
  is replaced by a constant for 1D units (a key or coordinate change)
  with a `tex1d` scene that varies t, or when a program shows it does
  not matter.
- **glCopyPixels of colours goes through the CPU**: the source is read
  back, transferred and uploaded again (`gl/design.md` 5). It goes this
  way also when no transfer operation is set, where a 2D-engine copy
  into the scratch texture would do. It is settled when the copy without
  transfer takes the 2D engine and `copypix` passes on the card and in
  the guest, or when a program shows the CPU path is fast enough.
- **The cost of the list branch in every list-able entry is not
  measured** (`glVertex3f` among them, `gl/design.md` 7). It is settled
  when the Quake 2, Quake III and Unreal Tournament time demos run
  within the noise of their figures in `docs/software.md`. If they do not,
  the hot entries get a second table, reached through a context pointer.
- **Two-sided lighting and the position's w, cases without a scene**:
  points under two-sided lighting and polygons in `GL_POINT` mode, and
  primitives with w = 0 or with w of mixed signs, are drawn but judged
  by no scene (`gl/design.md` 5, `docs/hw/3d.md` "Two-sided colours").
  It is settled when `light` and `xform` scenes judge them on the card
  and in the guest.
- **The cost of selection and feedback**: every draw in these modes
  allocates about 124 bytes a vertex and sets the pipeline up per vertex
  (`gl/design.md` 5). It is settled when a program that picks or feeds
  back large meshes is timed, or when the allocation and the setup
  happen once a draw.
- **The CPU vertex pipeline sets up its lights per vertex.**
  `gl_tnl_vertex` derives the lights and the normal matrix from the
  state at every call (`gl/design.md` 5). Feedback of a large lit mesh
  would want the setup once a primitive, and `swtnl.c` has `setup()` and
  `struct tnl_setup` for that split. It is settled when selection and
  feedback call a split setup, or when their timing shows it is not
  needed.
- **To verify: an incomplete cube map before an enabled complete 2D
  texture leaves the unit off** (GL 1.3 3.8.15/3.8.10, while Mesa takes
  the next complete target, `gl/design.md` 12). What NVIDIA's drivers of
  2003 did is not known. It is settled when a program shows which one it
  expects.
- **GL's switch point c = 0.5** (LINEAR magnification with
  NEAREST_MIPMAP_* minification): what the card does for lambda in (0,
  0.5] is not measured, and the scenes keep away from it (`gl/design.md`
  12). It is settled when a scene measures it, and gl/ follows GL there
  or records the difference.
- **Anisotropy on a point minification.** gl/ and the HAL leave
  anisotropy at 1 for GL_NEAREST and GL_NEAREST_MIPMAP_*, which the
  extension allows (`gl/design.md` 12). What the G92 does with
  MIN_FILTER_NEAREST and the anisotropy bits is not measured. It is
  settled when it is measured on the card and recorded in
  `docs/hw/3d.md`.
- **To verify: the swap's vsync wait on the test PC.** The ICD polls the
  line counter for the blank (35 of 1235 lines natively, 0.47 ms). A
  poll that steps over it copies within the first sixteenth of the frame
  past it, a tear in the picture's top sixteenth at most (`gl/design.md`
  6). In the VM one Quake 2 run under host load made 40.5 fps instead of
  60 (279 of 883 blanks missed, before the late copy). The Serious Sam
  TSE demo with vsync held 0.04 % of its frames a refresh more with the
  late copy, against 0.47 % without, and 54 of 16565 copies went after
  the blank (`docs/software.md` "The Serious Sam demos: the revolver's
  flash and the dips"). On the test PC four `gltest` runs, with 410
  waits in their longest window, have 0 or 1 missed blanks and 0 to 3
  late copies each, and a run of Unreal Tournament with 1105 waits has
  none (2026-12-15 to 2026-12-22). It is settled when the longer runs
  there show no missed blanks and no late copies either, or when the copy waits for the blank
  on the GPU: a vertical-blank interrupt in the VxD releasing a
  semaphore the channel acquires, with no poll and no tear.
- **Forced FSAA, not done or not judged** (`gl/design.md` 6, 12 and
  `docs/software.md` "Forced FSAA in the OpenGL games"). A resolve
  straight into the window is not done. It would save one pass: the copy
  is 0.37 ms a frame at 1024x768x32 on card B, about 5 % of Quake III's
  frame at 4x. Point and line smoothing are off under a forced level,
  and fractional widths and sizes go in coarser steps there. A changed
  setting reaches a live window only at its next size. The 128 MB VRAM
  margin is a guess, the check counts only the buffer objects that
  exist, and its fallback ran on the host only (on the 1 GB card the
  largest case, 1600x1200x32 at 8x, takes 198 MB and fits). The tab's
  cost line is Direct3D's (two back buffers and Z, `nv50_fsaa_cost`),
  while a GL window takes one multisampled colour buffer, its
  single-sampled picture and Z. There has been no forced-FSAA run on the
  test PC. Each item is settled when it is done, judged or dropped.
- **A buffer object for every texture, also 1x1**: the Serious Sam TSE
  demo deletes and makes small textures as it plays (its shadow maps).
  Each new chain is a `BO_ALLOC` of 35 us to 1.6 ms. The long ones come
  while the GPU is busy, since a free unmaps and the core's TLB flush
  waits for PGRAPH to go idle (`core/gr.c` `nv50_gr_tlb_flush`). A frame
  that makes 70 of them spends 4 ms there (`docs/software.md` "The
  Serious Sam demos: the revolver's flash and the dips"). It is settled
  when small chains come from a shared buffer (or freed chains are
  reused by size) and the demo's frames that make textures stay under a
  refresh, or when a game shows it does not matter.
- **An optional Quake 2 extension is not built**:
  `GL_SGIS_multitexture`, which Quake 2 uses when it is offered
  (`gl/design.md` 13, `docs/software.md` "Quake 2"). Quake 2's particles
  are drawn by `GL_EXT_point_parameters`, which is offered as GL 1.4's
  row. It is
  settled when `GL_SGIS_multitexture` is built with its scene and
  `caps.c` row, or recorded as not planned.

## Driver tab

- **The GeForce tab logs only to port 0xE9**, so on a PC its lines are
  lost, while nv50.drv and the HAL use the VxD's log ring there
  (`tab32/nv50cpl.c`, `vxd/design.md` 8). It is settled when `plog`
  follows `LogTo` through LOG_WRITE as the other clients do.
- **No Windows 98 SE export list for comctl32**, so the tab binds
  `CreatePropertySheetPageA` with GetProcAddress instead of importing it
  under `check_imports.py`'s audit (`tab32/README.md`,
  `tools/win98/exports/`). It is settled when the list is made from the
  reference VM's COMCTL32.DLL and the tab imports the function.

## Windows runtime

Here are the open questions about what the Windows 98 runtime does,
from the DirectX runtime to MTRR.VXD. The numbered ones come from
`docs/ddi/questions-settled.md`, and what is known of each stands there
and in `docs/ddi/runtime.md`.

- **Question 4: NOTHANDLED for a GetDriverInfo2 type.** The runtime
  goes on when a type is answered HANDLED with DDERR_CURRENTLYNOTAVAIL,
  the HAL's answer. Its reaction to DDHAL_DRIVER_NOTHANDLED is not
  known, and nothing depends on it. It is settled when a test build
  answers NOTHANDLED once and the log shows what follows.
- **Question 5: DriverInit's return value.** DriverInit returns 1.
  Whether ddraw passes it on as GetDriverInfo's dwContext and
  GetHeapAlignment's dwInstance is not known. It is settled when the HAL
  logs dwContext and compares it with its return value.
- **Question 14: render states 61 and 62.** SCENECAPTURE (62) arrives as
  1 in a DX7 context's first DrawPrimitives2 call. Whether it comes as 0
  when a scene ends and in DX8 contexts, and when the runtime sends
  EVICTMANAGEDTEXTURES (61), is not recorded. It is settled when someone
  reads the DP2 log of a DX7 sample and a DX8 game for them.
- **Question 15: lpdwRStates.** Whether the runtime expects the driver
  to mirror render states into its array (DX7), or for DX8 contexts
  too, is not known. The HAL does not mirror them, and nothing has
  missed it. It is settled when GetRenderState after a DP2 state change
  is checked in `d3dtest`.
- **Question 16: vertex and command buffer swapping.** The runtime
  accepts a driver that swaps nothing. When a DX6/7 application gets
  user-memory vertices (Sega Bass Fishing's flags 0x9), what swapping
  gains and what dwVertexLength/dwReqVertexBufSize mean then is not
  known. It is settled when a test build swaps and logs.
- **Questions 19 and 21: DX8 vertex and index buffers in VRAM.** Without
  the D3DBuffer callbacks (DDHAL_DDEXEBUFCALLBACKS), DX8 buffers stay in
  the runtime's system memory. Every draw copies its vertices into the
  ring and pushes indices inline, and the driver sees no Lock
  (`hal32/design.md` 17, 27). Not known: which callbacks create the
  buffers once they are registered, what dwLinearSize holds, and
  whether the Locks then reach the driver with
  DISCARDCONTENTS/NOOVERWRITE. It is settled when a test build registers
  the callbacks and logs a DX8 sample's buffers, and the HAL owns them
  or it is decided against.
- **Question 22: the two format lists.** Whether the runtime needs the
  DX8 GETFORMAT list to repeat lpTextureFormats, and what
  dwPrivateFormatBitCount does on 9x, is not known. The HAL keeps both
  lists in step. It is settled when a test build drops a format from one
  list and a DX7 and a DX8 program enumerate.
- **Question 25: gamma caps.** Whether DirectDraw offers
  IDirectDrawGammaControl, and d3d8 forwards SetGammaRamp, without
  DDCAPS2_PRIMARYGAMMA / D3DCAPS2_FULLSCREENGAMMA is not known. It is
  settled when `gammatest` runs on the VBE path, where the caps are off,
  and someone reads its "skip" lines.
- **Question 28: DX9 applications on the DX8-level device.** Which
  tokens reach the driver for a d3d9 program's vs_1_1/ps_1_1, whether
  `dcl` tokens are stripped, and whether GETD3DCAPS9 is needed are not
  known (`docs/ddi/runtime.md` 8). Nothing DX9 has been run, the DX9 SDK
  samples included, and whether Max Payne 2 renders through d3d8.dll or
  d3d9.dll is not recorded. It is settled when a d3d9 build of a
  d3d8test scene runs with the HAL's token log on.
- **Question 30: legacy state translation.** The TEXTUREMAPBLEND values
  reach the HAL as the application sets them, and the HAL translates
  them. Which values and which DX5 filter and address states the runtime
  turns into stage states besides is not known. It does MODULATE for
  Motorhead, and both paths work. It is settled when a `d3dtest legacy`
  run logs the stage states each context gets from the runtime.
- **Question 35: NVIDIA's fog interpolation.** Whether NVIDIA's Windows
  driver of the time interpolated fog z linearly on the screen or
  perspective-correctly under varying rhw is not known. W98NV50 does
  the latter. It is settled when a capture of a fog scene under NVIDIA's
  driver on a GeForce 8 is compared.
- **The Win16-lock census of games.** Which entries a DX7 and a DX8 game
  send without the Win16 lock is not recorded, apart from 3DMark2001
  SE's. GetFlipStatus and DllMain are not counted. The run needs hands
  on the keyboard. It is settled when `LockCensus` 1 has run over one
  DX7 and one DX8 game of `tests/games.md`, and the counts are in
  `docs/ddi/runtime.md` 5.
- **MTRR.VXD refuses write-combining** in the reference VM (BAR1,
  STATUS_NOT_SUPPORTED c00000bb) and on the test PC for the VBE
  framebuffer in BAR3 (c0000001), though it takes BAR1 on the test PC.
  The VxD falls back to PAT (`docs/hw/basics.md` "BAR1 write-combining",
  `docs/ddi/runtime.md` 13). Why MTRR.VXD refuses is not understood
  (`docs/hw/basics.md` "Not understood"). QEMU's CPU model, the MTRR
  count and the range are the candidates. It is settled when it is
  explained from MTRR.VXD's code or the MTRR state, or dropped.

## Applications

- **Deus Ex's colour sum in a fogged level**: its logo makes a pixel
  program with the colour sum and looks alike with and without
  `GL_EXT_secondary_color`, but no fogged level has been captured with
  the OpenGL renderer at GL 1.4.0 (`docs/software.md` "Deus Ex
  (v1.112fm)"). It is settled when a fogged area (a saved game) is
  captured with and without the extension's name and judged in
  `docs/software.md`.
- **The UT2003 demo's timer calibration** came out eight times too high
  once (25759 MHz, 2026-11-15), which made that Direct3D botmatch figure
  unusable (`docs/software.md` "Unreal Tournament 2003 demo (v2206)").
  Why is not known, and the VM's clocks are a guess. It is settled when
  it recurs and is traced, or when it is dropped after more clean runs.
- **The UT2003 demo's OpenGL renderer, not run**: the menus, other maps,
  a window, a 16-bpp desktop, and detail settings other than the
  reference ini. The benchmarks and a ten-minute match have run. It is
  settled when these are run once and recorded in `docs/software.md`.
- **Unreal Tournament's OpenGL renderer, not looked at**: what `LODBias`
  and `MaxAnisotropy` change in the picture, the two renderers side by
  side by eye, the editor (several viewports sharing textures), whether
  the stock renderer takes its one-pass fog on a third unit with four
  units reported, and why a loop of the intro takes longer with OpenGL
  (74.3 s against 68.3 s on the test PC, 76-79 s against 64-67 s in the
  VM) though the frame rates are level. The runs are in
  `docs/software.md` "Unreal Tournament 436 with its OpenGL renderer in
  the VM", "The bare-metal runs on the test PC". It is settled when one
  session covers them, or when they are dropped.
- **Motorhead's left column, test PC, GeForce GTS 250**: Motorhead
  (DirectX 5) shows a flickering column of changing colours, one pixel
  wide, at the left edge of its picture, which sits in the middle of a
  wider screen with black bars. The VM at 1600x1200 does not show it.
  Not known: whether the test PC's resolution brings it, whether the
  column is the clear colour or the border of a clamped texture, and
  since which version. It is settled when the cause is in
  `docs/software.md` and the column is gone or shown to be the game's
  own.
- **No game has uploaded precompressed RGB DXT1 data**: Unreal
  Tournament and Deus Ex pass their DXT1 textures as
  `GL_COMPRESSED_RGB_S3TC_DXT1_EXT` (index 3 of a three-colour block
  opaque black: the plan's T1, measured with `gdxt` and the `s3tc`
  scenes). The installed Unreal Tournament has no S3TC package (the
  second CD's textures), though, and Deus Ex's textures are paletted.
  Medal of Honor's demo has no `.dds` file. Only the UT2003 demo's RGBA
  DXT1/DXT3/DXT5 data has run. It is settled when Unreal Tournament's
  S3TC textures (or another program's RGB DXT1 data) run with
  `UseS3TC=True` and the picture is in `docs/software.md` "S3TC in the
  OpenGL programs".
- **Multisample pixel formats on the test PC, not run**: NeHe lesson 46
  and Soldier of Fortune II with `r_ext_multisample` on card A. Every
  case has run in the VM: full screen, at 16 bpp, at 2x to 8x and beside
  the tab's FSAA. It is settled when they have run once on the test PC
  and are recorded in `docs/software.md` "Multisample pixel formats in the
  OpenGL programs".
- **The DX8.1 SDK's VolumeFog against a reference**: it draws a white
  fog volume among green pillars on the HAL. The guest's runtime has
  only the reduced reference device, which renders nothing, so there is
  no picture to compare with. It is settled when a reference picture
  (the SDK's full reference rasterizer installed in a guest, or Windows
  XP with NVIDIA's driver) is compared in `docs/software.md` "DirectX 8.1
  SDK: Direct3D samples", or when it is dropped.
- **The Unreal Special Edition demo's fault at exit through Glide**,
  test PC, GeForce GTS 250: with dgVoodoo 1.50 Beta2 as its Glide the
  game ends in "illegal operation" in KERNEL32.DLL after "Shutting down
  Glide...", with registers inside the game's WinDrv.dll
  (`docs/software.md` "Unreal Special Edition demo"). The driver's log
  has no error line. Not known: whether the game, the wrapper or
  something the driver answers at the mode's return causes it. It is
  settled when the same exit is tried in the VM or on another driver,
  and the cause is in `docs/software.md`. The software renderer's
  dither and slow spots stay unverified there and matter less, since
  the wrapper shows neither.
- **DOS games on the games disk**: Duke Nukem 3D is measured, and Doom,
  Doom II, Comanche 3, Hexen and Wolfenstein 3D run on the test PC
  (`docs/software.md`). It is settled when the others, F-22 Lightning II
  among them, are tried in a full-screen DOS box and recorded in
  `docs/software.md`, or dropped.

## Tools, tests and environment

- **Two scene groups on Mesa 26.2.** `make gl-ref-check` passed on Mesa
  26.0.8 and has 14 failures on 26.2.4: 12 in `genmip/footprint`
  (`glTexSubImage3D` into a 32x32x16 base level gives error 0x502) and
  2 in `taa/off` (GL_MULTISAMPLE off, at 4x and 8x). Both groups pass on
  the card. The Mesa update is the likely cause, not a proven one. It is
  settled when each is a known difference with its reason in `gl-ref`,
  or its scene is corrected.
- **The ICD's census and test switches are not built**: `GlCensus` (log
  every name asked of DrvGetProcAddress, every entry at its first call,
  unknown enums, the pixel format, call counts), `GlExtOff` (hide named
  extensions to test a game's fallbacks) and a `GLSEH=1` build with
  framed gl* entries (`gl/design.md` 8). Without them, what a game calls
  is inferred from its strings and the stub lines (Wolfenstein's fog
  judged by screenshots, the UT2003 renderer's binding of
  glDrawRangeElements with `GL_EXT_bgra`). It is settled when the
  switches exist and a census run per game is in `docs/software.md`.
- **PBUS MMIO read faults in nv50tool's dump ranges** (0x1100 bit 3):
  only a rate-limited sample under nouveau is known, all in PFB
  0x100000-0x100fff. Over VFIO nobody acks the faults, so reading 0x9084
  after each register gives the full set. With it, `nv50tool dump` can
  skip the holes, or read and ack them as nouveau's bus/nv50.c:68 does.
  It is settled when the set is in `docs/hw/basics.md` "MMIO quirks" and
  the dump does one or the other.
- **ddtest's flip rates in a copy of the reference VM.** In each of
  three throwaway copies of the release checks the first ddtest run had
  one vsync check below its mark, `DDFLIP_WAIT` at 34.4 flips a second
  for 60 in one and `DDFLIP_INTERVAL2` at 24.4 and 24.2 for 30 in the
  others, and the run after it passed
  (2026-12-08). A fourth copy on the GeForce 8800 GT did the same,
  `DDFLIP_WAIT` at 34.9 (2026-12-12). The main image's gate runs pass.
  The copies start from the snapshot `clean-install`, run their first
  boots and have the capture device as their only screen. It is settled
  when the cause is known and ddtest or `docs/testing.md` 3.4 accounts
  for it.
- **The kit's fresh install, cases not run**: starting from Windows'
  "Standard PCI Graphics Adapter (VGA)" instead of VBEMP, a second
  install over a removed one (Windows then offers the copy in
  `INF\OTHER`), a colour depth change, and the first start at 640x480
  (the copy kept VBEMP's 1024x768). The runs on record are in
  `docs/testing.md` 3.4. Each case is settled when it has run once in a
  VM copy.
- **nv50core.vxd carries no version resource**, so Explorer shows no
  Version tab for it. The other four driver files have one
  (`docs/testing.md` 3.4). A VxD keeps its version as a 16-bit resource
  inside the LE file, which the Windows 98 DDK's adrc2vxd adds, and the
  Watcom build makes none. It is settled when the build adds one and
  Explorer shows the tab.
- **The video ROM shadow under KVM.** QEMU 10.2.1 stores the guest's
  writes into the read-only PAM range 0xC0000-0xCDFFF, so the VDD's
  blank fill destroys the VBIOS, and `romguard.py` restores it
  (`docs/environment.md` 5.7). The QEMU report in `issues/` is a draft,
  since its reading of QEMU's source is not checked against QEMU's tree.
  It is settled when QEMU honours the range under KVM and `romguard.py`
  is removed.
- **Crashes inside the VBIOS image, in the VM only.** After `VGATEST`
  returns to text mode in its window, its INT 10h AH=0Fh dies on an
  invalid instruction at C000:E570, in bytes that are data. Once, a
  windowed `COMMAND.COM /C NVSET.EXE` after 12 full-screen round trips
  ended in "fatal exception 0D at C000:0000FFFF" (2026-11-15). So did
  the fourth of four `rcremote run --capture 'dir ... /s /b'` in a row,
  each a full-screen `COMMAND.COM`, with four restores in romguard's
  log. The guest then stayed at the blue screen until a reset, and after
  the reset QEMU's `sendkey` reached nothing until the next clean boot
  (2026-11-29). So did `LFBTEST` started through rcagent on the
  GeForce 8800 GT, right after it returned to its window, with
  romguard's first restore of the boot one second after the fill
  (2026-12-12). Keys and Ctrl+Alt+Del reached nothing, and
  `system_reset` brought the guest back. The test PC finishes the same
  program. `VBEPACE` died the same way at 00C9:EF0A and 00C9:FF41, and
  there the ROM shadow is the cause (`docs/environment.md` 5.7): the
  image is blank when INT 10h AH=00h returns, and its first line of text
  came before `romguard.py` had the image back. It now waits for that.
  Duke Nukem 3D dies there too when it quits, and so does the next DOS
  program after a DOS box was terminated, each in the second of a restore
  in romguard's log (2026-12-27).
  For the others the shadow is the suspect, and the tools in the VM avoid
  `COMMAND.COM`. It is settled when the crashes are traced to the
  shadow (and go with the entry above), or reproduced on a PC.
- **To verify: the option ROM stop at a VM start** happened once
  (2026-11-14), and KVM's "emulation failure at EIP 0xa0000" restarts
  came before it. Most likely it was the iGPU's VGA memory decode, which
  has been switched off at every start since (`docs/environment.md`
  4.5). It is settled when a working week of VM starts shows no
  recurrence, or when it recurs with the decode off.
- **Ring-3 writes to a COM port under QEMU.** Whether a ring-3
  program's writes to COM1's ports reach QEMU's serial file is not
  established. A ring-3 program's writes to port 0xE9 reach QEMU's
  debugcon file, and the VxD's ring-0 writes to COM1 reach the serial
  file (`docs/environment.md` 5.9). It is settled when a
  Win16 or DOS test program's COM1 line appears in `$SERIAL`, or when
  the question is dropped (no part logs that way).
- **An SMB share for the guest.** Windows 98 needs SMB1 with
  LANMAN/NTLM, which current Samba disables and QEMU's built-in `smb=`
  cannot enable. The way is an smbd of our own (`server min protocol =
  NT1`, guest access) through `-netdev user,guestfwd=...`, plus the
  guest's network client (`docs/environment.md` 5.17). The gain is
  modest (the transfer disk, CD images and rcagent do the job). It is
  settled when the guest maps the share and sees a file `make deploy`
  put there, or when the share is dropped from `run-win98.sh` and
  `deploy.sh`.
- **The root helpers fix the reference host's addresses.**
  `w98nv50-gpu-bind` and `w98nv50-igpu-vgamem` hold the card's and the
  iGPU's PCI address in the file (by design, not the caller's), and
  `host-setup.sh` writes the card's address into the driverctl sudoers
  lines (`docs/environment.md` 3.5). On another host you edit three
  places. It is settled when `host-setup.sh` writes them from `vm.conf`
  at install time, which roadmap item 2 needs (`docs/history/plans/8800gt.md`).
- **The HAL's imports are audited by DLL name only.** A deny list of the
  KERNEL32 exports that start with the 16-bit thunk pattern (`mov cl, n`
  / `jmp`) would make the "no Win16 lock in a callback" rule mechanical.
  A holder that thunks deadlocks against a waiter that holds the Win16
  lock, until the 10 s takeover (`hal32/design.md` 3). It is settled
  when `check_imports` gains the list.
- **`install-display.sh`'s key sequence predates the GeForce tab**: it
  drives Display Properties blind to install a driver from an INF
  (`docs/tools.md`). It is settled when it is rechecked on a snapshot
  and fixed, or when the script is removed in favour of the manual
  steps.
- **`nouveau-dump.sh` reads a fixed set of ranges**. The fan work's
  PNVIO and PTHERM ranges were added by hand (`docs/tools.md`). It is
  settled when the script takes extra ranges on its command line.
- **`-D__MSVCRT_VERSION__=0x600`** would turn post-VC6 CRT calls into
  compile errors for the guest tools that import msvcrt (gdibench). The
  HAL and the ICD import none, and the current mingw-w64 defaults to
  0x600 already (`docs/toolchain.md`). It is settled when the define is
  pinned in `tools/win98/Makefile`, or dropped because no tool needs it.
- **To verify: the cost of a PIT read on a PC.** In the VM a ring-3
  `GetTickCount` costs about 14 us (two trapped PIT accesses). On a PC
  we expect about a microsecond. It is settled when it is measured on
  the test PC and recorded in `docs/environment.md` 5.18.
- **To verify: capview after a re-plug.** Without capd, capview's
  reader ends when the capture device is re-plugged. The script then
  waits for the device and starts again, a path nobody has seen run
  (`docs/environment.md` 5.14). It is settled when a re-plug with
  capview running (capd stopped) shows the window coming back.
- Not understood (pointers): `docs/hw/gts250.md` "Not understood" (the
  garbled POST of card A with the iGPU first after a cold boot) and
  `docs/hw/basics.md` "Not understood" (a card nouveau has not touched
  under vfio's bus reset after a power-off, and D3hot, not observed, so
  the host keeps `vfio-pci.disable_idle_d3=1`).
