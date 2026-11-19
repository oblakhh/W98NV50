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
- **OpenGL games to supply** (phase 8, read on the host 2026-11-15,
  `docs/compat.md` "OpenGL in the owner's games"): of the plan's titles
  `$GAMES_SRC` holds Return to Castle Wolfenstein 1.0, Unreal Tournament 436
  and the Unreal Tournament 2003 demo; Quake 2 (retail CD) and Quake III
  Arena 1.11 (retail CD, point releases on it) since the evening. The
  owner may supply Serious Sam and Soldier of Fortune II later; the
  others are not available. Missing: Jedi Knight II, Star Trek: Elite Force, Medal of Honor: Allied Assault,
  Soldier of Fortune II, American McGee's Alice, Serious Sam: The First
  Encounter and The Second Encounter, Unreal, the full Unreal Tournament
  2003 (opengl-plan.md section 13, "To provide"). Wolfenstein's copy has
  no demo; gate 8.4 no longer asks for the multiplayer `checkpoint` (the
  owner, 2026-11-16: the single player is enough).
- **Screens plugged in while Windows runs, and the second screen in a
  DOS box** (2026-11-18; needs hands at the screens, the test PC with
  the build that has `DISP_RESCAN`, i.e. after its next restart).
  **First results on the test PC (the build of d6fa1bf, 2026-11-19):**
  pulling and re-plugging the non-primary screen (the capture card on
  port 1, port 2 primary) is seen by the tab's rescan (`native: rescan:
  port 1: digital ... -> none` and back after 4 s) and its picture comes
  back (the owner); pulling the primary's screen changes nothing, by
  design (the rescan skips the primary's port). Still to run: steps 1-4
  below with the second screen plugged in after the start:
  1. Start Windows with one screen on port 1, "Second screen: Same
     picture" set. Plug the second screen into port 2. Open Display
     Properties > Settings > Advanced > GeForce: within 4 s the page
     names the screen on port 2 and it shows the desktop. Expected log
     lines: `native: rescan: port 2: none screen ... -> digital screen`,
     `settings: the screens changed`, `MODE_SET -> 0 ... secondary port
     2`.
  2. With the page open, pull that screen: within 4 s "Port 2: nothing
     found", the note "only one screen is connected". Plug it in again.
  3. The same with the screens swapped (the one left at boot on port 2,
     the other plugged into port 1): the desktop stays on port 2 and
     port 1 becomes the second screen; choosing "Port 1" as the primary
     and Apply moves the desktop.
  4. An analog screen (the DVI-I to VGA adapter) plugged into the free
     port: found by its EDID, or as "a screen without EDID" by the load
     test. Pulled while it shows the desktop it stays listed (the load
     test cannot run on a DAC in use): turn the second screen off and
     on.
  5. Plain DOS against the DOS box (`BENCH\VBEPACE.EXE`, C:\VBEPACE.LOG):
     `VBEPACE 20 vtpnf` from the DOS start-up entry and from Windows:
     does the white band flash at the top in phase f in plain DOS too,
     are the 33 ms flips of phases p and n there too.
- **The mini-VDD on the test PC** (2026-11-19, `docs/plans/minivdd-plan.md`).
  Seen there with the first build (d6fa1bf, port 2 the primary): the
  game on both screens, the way back, the rescan of the other port; the
  display start's protection gave up after 4.6 s and the frames from a
  wrong start stayed (`docs/hw/display.md` "Release and DOS boxes").
  With the build that has `DosRetrace` (the log's start says `minivdd:
  port 3DAh taken over from the VDD` and `minivdd: DosSecond 1 (...),
  DosFlip 1 (...), DosRetrace 1 (...)`), the capture card on port 1, the
  second screen on port 2, "Second screen: Same picture":
  1. Duke Nukem 3D for ten minutes as it was run on 2026-11-19 (port 2
     the primary). The half-drawn frames (the status bar in the middle):
     gone? The pace: better, the same, worse? Then `NVLOG`; the lines
     after the game: `minivdd: flip: vm ...: off (...): N trapped
     accesses, M start(s) written as one (...), L late; CR35 at most U
     us after the low bytes` (M near N/8, L 0, no `[W] minivdd: flip`
     line); `starts written with the raster in the sync a, after it b,
     ...; INT 10h 4F07h calls: ...` (where the game writes, and that it
     uses the protected-mode interface); `from one start to the next:
     ... one frame (14-20 ms) x, ... two frames (30-37 ms) y ...` (how
     even its flips are); `the port's own retrace bit seen set at lines
     p to q` (480 to 483 expected).
  2. The same ten minutes after `DOSRETR0.REG` and a restart: is the
     pace different by eye, and the "two frames" count in the log?
     `MINIVDD1.REG` and a restart put it back.
  3. **Port 1 the primary** (the arrangement in which the second screen
     did not show the DOS box): MS-DOS Prompt, Alt+Enter, and the game:
     what does the screen on port 2 show? The log: `native: dos box: the
     second screen's outputs (port 2, ...) onto head 0 ... (0)`, then
     `minivdd: POST_HIRES_TO_VGA: DAC ... SOR aaaaaaaa bbbbbbbb`: bit 0
     set in both words means both outputs on head 0 after the VBIOS's
     mode set; a second word of 0 means the VBIOS detached the second
     screen.
  4. Alt+Tab out of the game to the desktop and back (the VDD saves and
     restores its screen): both screens again, the game goes on?
  5. `VBEPACE 20 vnfpc` in a full-screen DOS box, as installed and after
     `DOSFLIP0.REG` and a restart: from C:\VBEPACE.LOG phase f's "the
     call's length" (130 us without the trap on 2026-11-18), phase v's
     "a 3D4h write and 3D5h read" and "the retrace bit's length" (105 us
     without, about 500 us with `DosRetrace`), the "<50ms" counts of
     phases n and p (flips a frame late: 10 and 12 of 5970 before). In
     phase f the white band jumps to the top now and then with `DosFlip`
     0, never with 1 (`tools/capture/capwatch.py`). Phase c moves the
     picture eight lines up and down (the log: two starts `written
     late`, then `written at once`).
  6. Ctrl+Alt+Del and Esc on the desktop, a shut down, a restart: as
     before.
  7. If anything is worse than before: `MINIVDD0.REG`, restart (the log
     then says `minivdd: MiniVDD 0`), and the DOS box is the one of
     2026-11-18.
- **Upstream bug reports to file** (`issues/`, gitignored): envytools rnndb
  CR0C/CR0D/CR35 and the G80 head raster position (ready); driverctl's
  files installed at `/` on Ubuntu (ready); Open Watcom 2
  `__segname("_TEXT")` dangling fixup in vmdisp9x's 16-bit drivers
  (ready); vesamini never finishing Windows shutdown on the G92 (draft:
  reproduce with an upstream Open Watcom 1.9 build first); QuickInstall's
  El Torito loader dividing by zero under SeaBIOS (ready).
- **Public release** (`docs/public-release.md`): the items marked "for
  the owner" there, in particular the `ref/` policy.
- **Live design doc**: the repository is the source of truth since
  2026-11-13 (`docs/DESIGN.md`); the live copy is a snapshot. Decide
  whether to keep refreshing it at milestones or to retire it
  (reasoning in `docs/DESIGN.md`, "Where this document lives").

## 2. Stabilisation (the current track)

In the agreed order (after this one, the remaining items of this file,
sections 2-7, before OpenGL; owner, 2026-11-14; item 12, crash
protection, done 2026-11-14, docs/plans/seh-plan.md):

1. **DOS boxes** (2026-11-14): the full-screen round trip works in the
   VM again (12 in a row; `docs/hw/display.md` "Release and DOS boxes")
   and the windowed box is not stale after it, without a mini-VDD; so it
   does on the i3 PC without the VM's aids and without the retry
   (2026-11-15, `docs/hw/display.md` "Release and DOS boxes"). Left:
   - **the mini-VDD** (2026-11-19, `docs/plans/minivdd-plan.md`,
     `vxd/minivdd.c`): nv50core.vxd registers twelve of the VDD's
     functions; the display is released in PRE_HIRES_TO_VGA, before the
     VBIOS's mode set, and the screen is reported lost there, which
     closes the gap an OpenGL swap had between the VBIOS's takeover and
     `SwitchToBgnd`'s report on the native path (`docs/ddi/runtime.md`
     15a; the VBE path's by the code, not run). Run in the VM only. The
     VDD's blank fill of the pages 0xB8-0xC7 is the same with it
     (`docs/ddi/runtime.md` section 13). Left: the test PC (section 1);
     a GL program drawing across the switch with it (gltest's `swap:`
     cases were not rerun);
   - **the VBE path's way back from a full-screen DOS box fails in the
     VM** (2026-11-16, `NativeDisplay=0`, romguard running, no GL
     program involved): `RestoreDesktopMode`'s 4F02h 0118h answers 014F
     and the desktop stays dark ("SET FAILED"); Windows goes on and
     shuts down through nvagent. The same answer met `gltest
     swap:mode`'s third mode set of a session (0112h after the boot's
     0118h worked, 0117h and 0118h after it did not). `docs/hw/display.md`
     has the earlier case (2026-11-06) and the VBIOS's mode list
     changing with the displays; why it refuses is not known, and
     `RestoreDesktopMode` does not try `FallbackMode`;
   - a DOS box started full screen by a PIF is untried (DOS programs in
     graphics modes work: `docs/hw/display.md` "Release and DOS boxes");
   - **the second screen in a DOS box** (2026-11-18, the test PC;
     `docs/hw/display.md` "Release and DOS boxes"): with port 1 the
     primary the VBIOS left the second screen's output on head 1, which
     kept scanning the desktop's surface. Since 2026-11-19 the release
     for a DOS box comes before the VBIOS's mode set and puts that
     output on head 0 first (`DosSecond` 1, the default; 0: head 1 off).
     In the VM the VBIOS then detaches an output nothing is connected
     to; on the test PC it kept a connected screen's output on head 0
     when port 2 was the primary. Open: the same with port 1 the primary
     and two screens (section 1). If the VBIOS detaches it there too the
     second screen is dark in the DOS box, and showing the DOS box on it
     would need the output attached again after every mode set of the
     VBIOS, through the VBIOS's own channel: not tried;
   - **a frame from a wrong display start in DOS games that flip pages**
     (Duke Nukem 3D's "status bar in the middle", `docs/compat.md`): the
     VBIOS's three byte writes against the display's latch. Since
     2026-11-19 the driver traps the CRTC ports of a DOS VM in a VBE
     mode and writes the three registers as one (`DosFlip` 1, the
     default; `docs/hw/display.md` "Release and DOS boxes"). The first
     build gave the protection up on the test PC after one time-out
     (the VM off the CPU between two writes); the rule now counts the
     VM's own execution time and needs three in a row. Run in the VM.
     Open: the game on the test PC with it (section 1), the same run in
     plain DOS (`VBEPACE 20 vf` from the DOS start-up entry);
   - **a DOS game's uneven pacing** (`docs/compat.md`): the driver holds
     nothing up (measured 2026-11-18, and again on 2026-11-19: no
     time-out of VMM 5 ms late in 7.5 minutes of the game). Duke Nukem
     3D flips through the protected-mode interface, whose wait for the
     retrace is a poll of port 3DAh; under Windows it misses the 105 us
     bit now and then and a frame is shown twice. Since 2026-11-19 the
     driver makes the bit last 16 lines for a DOS program in a VBE mode
     (`DosRetrace` 1, the default): a third as many late flips with
     `VBEPACE` in the VM. Open: the game on the test PC with it and
     without (section 1; the log now has the flips' spacing and where in
     the raster they are written); the same in plain DOS; the game with
     sound (another VxD's time-outs ran up to 208 ms late in a session
     with sound on, the owner's measurement); a probe in the VxD that
     tells interrupts held off from a system-management interrupt is not
     built. Serving 4F07h in the driver (the BIOS call that waits takes
     two frames, 33.4 ms) was looked at and not built: no program seen
     uses that call (the game does not), a V86 hook would not reach the
     protected-mode interface, and waiting for the display in ring 0
     would hold the game's 120 Hz timer up;
   - **the VM only**: after `VGATEST` returns to text mode in its window,
     its INT 10h AH=0Fh dies on "an invalid instruction" at C000:E570,
     inside the VBIOS image at bytes that are data (2026-11-15); on the i3
     the same program finishes. The VM's ROM shadow (QEMU's RAM copy, kept
     by romguard) is the suspect. A second case, 2026-11-15 evening: a
     windowed `COMMAND.COM /C NVSET.EXE ...` (nvremote `run --capture`)
     after 12 full-screen DOS round trips and a 3DMark run ended in
     Windows' blue screen "A fatal exception 0D has occurred at
     C000:0000FFFF" (read from B800:0 through QEMU's `xp`); the run just
     before it worked, a key closed the DOS box and the desktop came back
     whole. Tools in the VM avoid `COMMAND.COM` where they can
     (`tools/vm/run3dm.sh` runs NVSET through nvagent directly);
   - a native mode set that fails twice ended dark: the VBE fallback's
     4F02 answered 014F after the FULL release and the shutdown then hung
     (`docs/hw/display.md` "Recovering a wedged engine"). The new give-up
     (B: an engine re-initialised without a mode, released LEAVE;
     `DispFallback` 0/1/2 chooses) is in since 2026-11-15. On the i3 none
     of the three lights the screen: 4F02h answers 014F after each, the
     restart works after each (`docs/hw/display.md` "Recovering a wedged
     engine"). Next: M4, a trace of the failing 4F02h, or a fallback that
     does not depend on the VBIOS (a native set of a safe mode).

Also in this track:

- **Fault answers not exercised** (item 12, docs/plans/seh-plan.md
  section 13 item 10): Clear2, Clear and SetRenderTarget cannot be
  reached (DirectX 9.0c's runtime sends the clears and targets of every
  interface, the DX3 viewport's Clear included, as DrawPrimitives2
  tokens; `d3dtest entries`, 2026-11-17), so their frames and answers are
  untested by a fault; DriverInit's and DllMain's frames are covered by
  the gates passing with them, not by an injected fault. GetDriverState
  and ContextDestroyAll were driven by one on 2026-11-17
  (docs/ddi/runtime.md section 10).
- **3DMark2001 SE 0.2 % lower with the fault frame** (item 12,
  docs/compat.md, 2026-11-14): four pairs of runs, both orders, the frame
  lower in each (-0.14 to -0.27 %); its measured cost (4.2 ns an entry,
  about a million entries a run) is a hundredth of that. Inside the 0.5 %
  criterion; what makes it is not known (stack depth, alignment, the
  extra call level of `hal_call`?). Settles with the HAL's profile on a
  pair of runs, or a variant of `hal_call` inlined into the wrappers.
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
  GetFlipStatus and GetDriverState, which no run of 2026-11-14 called
  (Clear, Clear2 and SetRenderTarget are never called, 2026-11-17). The
  games need hands on the keyboard.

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
- **An owner that dies with an interrupt pending costs the next boot
  four minutes** (the rest of the "silent hang" item, closed 2026-11-15:
  `docs/hw/display.md` "What survives the VM's POST"). The core unarms
  at every open and fini and the VxD quiesces the card at a shut down and
  a restart, so a session that ends normally leaves nothing armed. After
  a killed QEMU or tool with a source pending, Windows still crawls
  through the storm from VPICD's start until the VxD's open unarms (263 s
  in the VM, then a normal desktop); ending it earlier needs the unarm
  in a static VxD's Sys_Critical_Init, before interrupts are on. Not
  tried: "Restart in MS-DOS mode" (which messages arrive), and the i3 (a
  PC's reset clears the card; the quiesce runs there all the same).
  12.3 ran on 2026-11-18 (M1 yes, M2 no: after the PDISPLAY reset only
  the VBIOS's scripts bring the picture back, docs/hw/display.md); rung 3
  stays off. Open: whether the display scripts alone (without the memory
  and clock init) restore it. Still to run: VM 11.6; the
  early take does not kill a set under Linux, so rung 1 after it is
  measured in the VM only.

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
  ddtest 273, d3dtest 296 (with the 4 MiB ring; the first run lost 27
  to the 1 MiB one), d3dtest legacy 109, d3d8test 341, d3d8test fsaa 144,
  gammatest 176 lines, 0 failures, no FAULT and no [E] line in any; a
  new driver file goes in through WININIT.INI's `[rename]` and a restart
  through nvremote (no hidden console program may run then:
  docs/environment.md); five full-screen DOS box round trips with readable
  text, the desktop back each time, every MODE_SET 0 at the first try
  (no re-take retry), without the VM's aids (romguard, the iGPU's VGA
  memory). Not yet run there: games. Untried there: port 0xE9 reading back 0xE9 under
  QEMU's `-debugcon` (QEMU's `readback` default, from its source), whether
  the VxD loads and logs while Windows runs vga.drv, the real-mode REGEDIT
  import of `vgamode.reg`.
- **Fresh install of the kit** passed in a VM copy on 2026-11-18
  (docs/testing.md 3.4: install, the four test programs, a mode change,
  the tab, the way back to VGA). Not covered by that run: starting from
  Windows' "Standard PCI Graphics Adapter (VGA)" instead of VBEMP, a
  second install over a removed one (Windows then offers the copy in
  `INF\OTHER`), a colour depth change, and the first start on 640x480
  (the copy kept VBEMP's 1024x768). `BENCH\DISPPROBE.EXE` in the kit is
  not an 8.3 name, which `baremetal.sh` promises (a FAT copy gets
  `DISPPR~1.EXE` as its short name).

## 3. Direct3D and the HAL (`hal32/`)

### Found on the i3 (gate 8.5's runs, 2026-11-18)

- **The UT2003 demo's last Direct3D frame on the desktop after its exit:
  fixed; `d3d8test exit` passes on the i3 too** (the build of e40aebd,
  installed there 2026-11-18 12:2x: 0 of 24 points red, 0 failures; the
  demo's own exit there not yet repeated). Reproduced in the VM (card B,
  the same 3 of 3 exits; GDI's screen read out of VRAM with fbdump and
  through GDI alike): the demo destroys its window before it releases
  the device, Windows repaints the desktop into the back buffer, which is
  GDI's screen memory after the demo's odd number of flips (2311), and
  the runtime's release then flips back to it (flags 0x01000000) and
  destroys the chain. The demo's last two DrawPrimitives2 calls (two
  thirds of a frame, never presented) waited in the render target's
  shadow, and that last Flip copied the shadow over the repainted
  desktop. Since 2026-11-18 nv50.drv counts its screen draws while a
  chain exists and the HAL drops a shadow's draws that GDI has drawn
  over since (hal32/README.md, render targets); `d3d8test exit` checks
  it (24 of 24 points red before, 0 after). Not counted: GDI drawing
  that goes to the DIB engine without nv50.drv's BitBlt and ExtTextOut
  (Output, StretchBlt, StretchDIBits, a stretched wallpaper); a repaint
  of the desktop still counts through its icons, labels and the taskbar.

### To confirm in the VM (written and unit-tested, not yet run there)

- **The texture-register group rule**: measured 2026-11-08 (APS, 110 1:1
  frames: 0 blocks with the aligned placement, 18 in 15 frames with the
  old one, PsDebug 0x10; docs/hw/3d.md); left: 0x30 (old placement, a wait
  after every fetch: none expected), which needs the frame detector of
  then again (kept outside the repository), and for `make hw-test`:
  a full-screen draw of two fetches in flight that share a group, the
  second from a large texture at scattered coordinates, counting pixels
  whose result holds the second fetch's coordinates.

### Not implemented or not measured

- **COLORKEYBLENDENABLE** (DX7: key texels blended as transparent
  black): logged, no COLORKEYBLEND cap; keys on bump or DXT textures are
  ignored (logged). Plain colour keying works (`d3dtest ckey`, 35 lines,
  0 failures, 2026-11-10; D3DPTEXTURECAPS_TRANSPARENCY offered).

- **Lines**: drawn with the hardware's (GL) rules; D3D's last pixel
  (LASTPIXEL) and row choice differ in 11 pixels of d3dtest's line scene
  (known gap).
- **Vertex blending**: `wMaxVertexBlendMatrices` is 0.
- **Not advertised**: range fog, edge antialiasing; D3DRENDERSTATE_ANTIALIAS
  is ignored (EnvCube asks for SORTINDEPENDENT on its cube faces).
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
- **Vertex attribute formats** UBYTE4 (USCALED) and D3DCOLOR as shader
  inputs: parsed, never fetched on the card for vertex shaders (settle with
  a d3d8test skinning-index scene).
- **Runtime behaviour once VertexShaderVersion != 0**: whether the runtime
  still refuses SKIP / non-FVF declaration types for fixed-function use.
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
- **BumpEarth** (SDK sample, not our bug): fails on any device rebuild;
  with L6V5U5 offered, whether the rebuild picks it and runs is to be seen.

## 4. Shader compiler (`shader/`)

- **One colour output only** in the NV50 backend (MRT was phase 7).
- **Table fog behind a programmable vertex shader** and fixed-function fog
  after ps < 3.0 pixel shaders: generated (FF.md §8); the fragment
  position input was confirmed on the card by `make hw-test` on 2026-11-08
  for the fixtures, but the card runner checks it only at w = 1
  (`shader/tests/gpu/gpu_stage.c`).
- **`shader-gpu ff` logs render-target faults**: 567 times in one
  `make hw-test` run (2026-11-15; 581 with the build before the 32 MiB
  scanout window, so not that change's) `gr: TRAP_PROP ... RT_FAULT` and
  `fb: trapped write at 20002000 ... [PROP] subclient 0 [RT0] reason
  00000002 [PAGE_NOT_PRESENT]`, the address a 4 KiB BO of the test. The
  run's verdicts are unchanged (63834 checks, 0 fail). Which draw of
  `ff_gpu.c` renders with a target that is not mapped (a freed or not yet
  bound colour target) is not looked at.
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
- **The 32 MiB scanout window on the card** (`NV50_BAR1_IDENT_DEFAULT`,
  2026-11-15, written and unit-tested; docs/hw/display.md "Framebuffer
  placement"). **On the i3 (card A, 2026-11-15)**: the boot logs `BAR1 VM
  with 32768 KiB identity window` and nv50.drv's `32768 KB window`;
  `ddtest flipat 1920 1080 32 1` and `... 2` pass (display starts
  8f0000, 10e0000, 100000, each once; every back buffer's GPU fill read
  back through BAR1 right), and the HOLD shows the third buffer at VRAM
  10e0000, above the old 16 MiB, on the capture card: top half red (GPU),
  bottom half green (CPU through BAR1). In the VM `ddtest` whole passes
  (273, 0 failures); `flipat` at 1920x1200, 1920x1080 and 1600x1200 cannot
  run there now: card B sees only an analog screen without EDID (9 of 21
  modes, up to 1024x768), so SetDisplayMode refuses. With the EIZO on
  card B's DVI-D (2026-11-15): `flipat` 1920x1200x32 with 1 and 2 back
  buffers, 1920x1080x32 and 1600x1200x32 with 2 pass (the third buffer
  at VRAM 12a0000), and the 60 s HOLD has the head scanning the buffer at
  12a0000 (the picture there not looked at; on the i3 the capture card
  showed it right). The i3's DOS box round trips with this build: every
  MODE_SET 0. `NativeDisplay=0` on the i3 (2026-11-15): `dd: framebuffer
  at VRAM 00000000 ... window 16384 KB (VBE path)`, the HAL's budgets 240 /
  686 MB; `flipat 1600 1200 32 1` and `1024 768 32 2` pass; `1600 1200 32
  2` (22 MB) is refused by the HAL as the cap intends, and DirectDraw then
  builds the chain itself in system memory (the front at 7ffc5000) whose
  flips never move the display start: `flipat` counts that as 3 failures
  where it should say "emulated" (a test-side fix). Left: `make hw-test`
  (the larger identity range at BAR init).
- **PBUS MMIO read faults** (0x1100 bit 3): the full set of addresses in
  nv50tool's dump ranges that raise one, and what `nv50tool dump` should
  do about them. Under nouveau only a rate-limited sample is visible, all
  in PFB 0x100000-0x100fff. Over VFIO nobody acks the interrupt, so read
  0x9084 after each register to get the full set; then decide whether the
  dump skips the holes or reads them and acks (0x1100 bit 3 is what nouveau
  writes, bus/nv50.c:68).
- **VGA DAC writes in direct-colour VBE modes**: answered for 8 bpp
  (palette through the DAC works); open for 16/32 bpp gamma. Moot on the
  native path.
- **NV50_2D colour key**: source keying matches DirectDraw (measured);
  destination keying is left to emulation.
- **Fan control**: trip-point VBIOS tables are not driven (left as the
  VBIOS set them); nouveau's hardware thermal alarms
  (0x20480/0x204c0/0x204c4/0x20414) are not programmed (no PBUS therm
  interrupt handler). The tick logs its worst lateness of each minute
  when it reaches 5 ms (`therm: tick: up to N ms late`, vxd/main.c,
  2026-11-18); on the i3 the time stamps of a session with five DOS
  boxes show 3 ms of drift a minute on the desktop and 16 to 26 in a DOS
  box, no single gap.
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

## 6. OpenGL (`gl/`, phase 8)

Step by step in docs/plans/opengl-plan.md section 8; what G1, G2, G5,
G8 (2026-11-15, the card and the guest 2026-11-16), G9, G10, G11, G18,
G21 and G22 (2026-11-16) left open:

- **Unreal Tournament's black flicker** (docs/compat.md "The owner's
  findings of 2026-11-16"): in the lightmaps the game uploads (dark for
  single frames); nothing in gl/ was found to add to it. Still there on
  the owner's second look (2026-11-17), who accepted gate 8.7 with it (a
  Direct3D title). Not measured: whether the game's Direct3D renderer
  gets the same dark frames (an upload log in the HAL's TEXBLT path
  would tell).
- **Flat shading, what is not covered** (2026-11-17, docs/hw/3d.md):
  flat lines and points under perspective have no scene of their own
  (`basic/flat` draws them at w = 1); vertex fog rides in its own input
  and stays interpolated under D3DSHADE_FLAT, as before (the reference
  rasteriser's flat fog is not compared); the fixed-function pixel
  programs double when a program switches the shade model with
  otherwise equal state (a key bit).
- **Unreal Tournament 2003's OpenGL renderer, what is not done or not
  looked at** (G22, docs/compat.md): the i3 (gate 8.9; the owner looked
  at the fly-by at 1x and 4x on 2026-11-16: right); a played match, the menus, other maps, a window, 16 bpp; its
  detail settings other than the owner's ini. The full game is not
  supplied.
- **The vertex copies** (G22; measured by docs/plans/gl-perf-plan.md
  GP0, 2026-11-16): every array draw copies the vertices of its range
  and sends its indices inline: Unreal Tournament 2003's fly-by copies
  2.24 MiB a frame (`memcpy` 17.8 % of the CPU's time, 2.6 GB/s, the
  BAR1 write rate under VFIO). The HAL copies 1.0 to 1.3 MB a frame of
  the same benchmark at about the same rate: 73 % of its draws reuse a
  copy made earlier in the same DrawPrimitives2 call, a bracket GL has
  not for client arrays. The read-back after each copy is gone since
  GP1 (2026-11-16). What remains of the bytes would need
  `GL_NV_vertex_array_range` with `wglAllocateMemoryNV` (the plan's 5.2:
  offered only if a game refuses without; deferred until the copy steps
  are measured, docs/compat.md, gl-perf-plan D1); not designed.
- **glFinish waits for everything sent** (G22): Unreal Tournament 2003
  and Quake III call it every frame. At 1024x768 the wait is the GPU's
  backlog (GP0: the fly-by waits 0.92 ms a frame for 6.1 kicked batches,
  a third of the frame's words; Quake III 1.12 ms, three quarters of
  its words); at 640x480 the fly-by waits 0.04 ms. The GPU also idles at
  each frame's start until the next first kick. Treating a per-frame
  glFinish before a swap as a flush would remove the wait and is not
  GL; left as it is.
- **`GL_KICK_WORDS` (4096) is a first value** (G22): GP0 compared 65536
  (the fly-by 147.7 and 149.5 fps against 198.1 and 199.1: the GPU gets
  the frame late) and kicks without a fence inside a frame (200.9 and
  201.2: a fence costs about 1 %); the sweep of 1024 to 8192 words and
  an early first kick after glFinish are gl-perf-plan GP4.
- **nv50gl.dll reads the clock once a batch** (gl-perf GP0, 2026-11-16):
  `gl32/vxd.c glv_settings` calls `GetTickCount` to age the driver's
  anisotropy setting at the first textured draw of every batch, and the
  swap reads it three or four times; in the VM a call is a PIT read in
  VMM, about 14 us (docs/environment.md 5.18). Ring 0 is 6.8 % of the
  fly-by's profile, 1.9 % with the question every 64 batches (an
  experiment build); the frame rate does not move at 1024x768 (GPU
  bound). gl-perf-plan GP1b, not built.
- **GP1 on the i3** (2026-11-16): the vertex copies without a read-back
  are checked on card B in the VM (write-combined BAR1) and on Linux
  (uncached BAR1), not on bare metal (gl-perf-plan P2; the i3 is another
  agent's while this was written).
- **A mipmapped cube map is not judged on the card or in the guest**
  (G21): the `cube` scenes sample level 0; the levels of each face are
  the host tests' alone. Cube maps with `GL_TEXTURE_BASE_LEVEL` and
  `GL_TEXTURE_MAX_LEVEL` (G18's parameters, merged per face) have no
  test of their own.
- **GL_TEXTURE_WRAP_R is taken without GL 1.2** (G22, gl/tex.c): while
  `GL_ARB_texture_cube_map` is reported, on the 2D and the cube target,
  kept and answered, used by nothing (Unreal Tournament 2003 sets it on
  its cube maps). GL 1.1 has no such parameter, so a program probing for
  GL_INVALID_ENUM would see a GL 1.2 answer under a 1.1 version string.
- **The Direct3D botmatch number of 2026-11-15 for the UT2003 demo
  (241.7 fps) is not usable** (G22, docs/compat.md): that run's game
  timer was calibrated at 25759 MHz. Why the game's calibration came out
  eight times too high once is not known (the VM's clocks, 5.18 of
  docs/environment.md).
- **Two-sided lighting is not drawn** (G21): GL_LIGHT_MODEL_TWO_SIDE is
  kept and answered, logged once; both faces are lit with the front
  material and the normal as given. It needs a back colour output in
  the generated vertex program, its linkage (BFC0, link.c sets BFC0_ID =
  FFC0_ID) and VERTEX_TWO_SIDE_ENABLE: shared generator and back end.
  Built when a program needs it (UT2003's renderer is not known to).
- **glMaterial between glBegin and glEnd** applies to the whole
  primitive (the value at glEnd; logged once a context): GL lets the
  vertices after it have the new material. GL_COLOR_MATERIAL is the way
  programs vary materials per vertex, and it is exact.
- **Colour material from glColor is the byte colour** (G21): the vertex
  colour goes to the program as bytes (both immediate layouts, as the
  first group's games need), so a tracked material is the colour
  rounded to 8 bits and clamped to [0, 1]; GL 1.1 keeps glColor's floats
  (an over-bright 2.0 would light twice as much). glGetMaterial answers
  the float colour.
- **An incomplete cube map before an enabled complete 2D texture leaves
  the unit off** (G21, gl/tex.c `gl_tex_validate`): GL 1.3 3.8.15 lists
  the cube map first and 3.8.10 makes the unit as if disabled; Mesa takes
  the next enabled target with a complete texture (gl-ref's known
  `cube/incomplete-2d`). What NVIDIA's drivers of 2003 did is not known
  here.
- **GL_LIGHT_MODEL_COLOR_CONTROL (GL 1.2's separate specular colour)**
  is refused (GL_INVALID_ENUM; `GL_EXT_rescale_normal` is in since G22); the
  generator's single colour (`FFVS_GLL_SUMSPEC`) is a key bit apart, so
  the separate colour is a small step when a program asks.

- **glVertex4 with w != 1** is sent as (x/w, y/w, z/w, 1) (gl/imm.c,
  logged once): exact for clipping and interpolation only when all
  vertices of a primitive share their w, and w = 0 is dropped. The
  fixed-function vertex generator takes the input w as 1, Direct3D's
  rule (shader/frontend/ffvs.c gen_transform); GL needs a new key bit
  (the input w as given) in the shared generator. Decided 2026-11-15:
  deferred until a program needs it (none of the plan's games calls
  glVertex4, 5.1; the key bit would touch the D3D path's generator).
- **glClear under a partial stencil write mask** clears every stencil
  bit (logged once). Whether CLEAR_BUFFERS honours STENCIL_FRONT_MASK is
  not measured; Mesa's state tracker draws a quad for masked clears.
- **glReadPixels reads its staging buffer through BAR1** (VRAM, uncached
  reads, one at a time byte by byte), depth and stencil (G9, copied by
  M2MF) as colour: fine for single depths and the scenes, slow for whole
  buffers. Measured in the VM (G9): Quake III's developer setting
  `r_measureOverdraw 1` reads the 1024x768 stencil every frame and the
  game runs at about 2 frames a second (49 frames in about 22 s; some
  0.5 us an uncached read); a 1024x768 colour screenshot reads four bytes
  a pixel the same way. Every read also waits for the frame so far
  (Serious Sam's lens flares: G20). Quake III's flares, the plan's reason
  for the depth read, make none in either retail binary (docs/compat.md).
  The fix when a program needs it: a staging buffer in system memory
  written by M2MF and read cached by the CPU, as the HAL's Z lock does
  (hal32/d3d/shadow.c; gl_os would need a system-memory flag).
- **glMultiTexCoordARB takes unit numbers 0 and 1 as targets** (G9,
  logged once): Quake III's `r_primitives 3` passes them; GL says
  GL_INVALID_ENUM, Mesa masks the target's low three bits. Other
  invalid targets stay errors.
- **Depth and stencil read-back (G9), what is not done**: a stencil read
  as GL_BITMAP is refused (GL_INVALID_OPERATION, logged once); the depth
  read gives the stored float whatever depth bits the pixel format
  reports (the buffer is Z32_FLOAT for 16 and 24 bits alike: a 16-bit
  format reads more precision than it names); pixel transfer (depth
  scale and bias, index shift and offset, the stencil map) is not
  applied: glPixelTransfer and glPixelMap are stubs.
- **106 of the 336 entries are stubs** (1D textures, display list
  creation, pixel rectangles, evaluators, selection, glEdgeFlag,
  glPushClientAttrib/glPopClientAttrib, ...): each sets
  GL_INVALID_OPERATION and logs "gl: glXxx not implemented" once.
  glEnable of a capability not drawn yet (stipples, logic op, polygon
  smoothing, 1D textures, GL_AUTO_NORMAL) is recorded and logged once;
  GL_FOG is drawn since G10, lighting and coordinate generation since
  G21.
- **No display list is ever defined** (G9): glNewList, glEndList,
  glGenLists and glListBase are stubs; glCallList and glCallLists accept
  any list as one that is not defined (nothing is called, no error,
  logged once a context), glIsList answers FALSE, glDeleteLists ignores
  its names. A program that builds lists draws nothing of them (the
  stub lines name it); G12/G17 if one is found.
- **Textures (G5)**: not implemented and refused with
  GL_INVALID_OPERATION and one log line: 1D textures, images with a
  border, proxy targets, GL_COLOR_INDEX images; stubs: glCopyTexImage*,
  glCopyTexSubImage*, glGetTexImage,
  glGetTexLevelParameter* (G19), glPrioritizeTextures,
  glAreTexturesResident (G17 if Unreal asks). GL_TEXTURE_PRIORITY is
  kept and ignored. The texture matrix is applied since G21.
- **Level 0 re-specified at another size or texel size drops the other
  levels from the new chain** (gl/tex.c, logged once a texture): GL keeps
  them (the texture is incomplete until they match again), so a program
  that changes level 0 back to the old size must give the levels again.
  A level that does not follow level 0's chain is recorded but not
  stored. None of the plan's games does either.
- **Two texture units** (G18): `GL_MAX_TEXTURE_UNITS_ARB` stays 2. The
  plan's units 3 and 4 are not built: the immediate-mode vertex layout
  (`struct gl_vtx`, 36 bytes with two coordinate sets) and the array
  binding carry two, and the lighting and coordinate-generation work
  (G12/G21) changes both files at the same time. Unreal Tournament's
  later renderer runs with two (lightmaps in one pass); its fog in one
  pass (combine4 on a third unit) and its one-pass detail textures (a
  fourth) stay off. G21 is merged since 2026-11-16 (it added a 64-byte
  layout with two sets of four coordinates), so this is free to start,
  with scene group `mtex4`, which gate 8.9 names: Unreal Tournament
  2003's demo ran on two units (its `MaxTextureUnits=8` cut to the
  reported 2; more passes than Direct3D's renderer needs).
- **Combine (G18), what is not done or not judged**: the EXT extension's
  limits on the operands (its Arg2 only from the alpha) are not enforced:
  the ARB one's set is taken under both names. `GL_TEXTUREn_ARB` as a
  source is taken only with `GL_NV_texture_env_combine4` reported
  (combine4 has it); `GL_ARB_texture_env_crossbar`, which the Unreal
  Tournament 2003 demo looks for, is the same selector and is not
  reported: its rule for a unit that is off differs from combine4's and
  is not looked at (here such a source reads (0, 0, 0, 1)).
  `GL_ARB_texture_env_dot3` is not mapped (the generators' DOTPRODUCT3
  is there; no game of the owner's names it). **No game has used
  combine4 or a scale on anything but GL_MODULATE**: Unreal Tournament
  with two units sets MODULATE at twice and INTERPOLATE only; the rest
  is covered by the scenes alone.
- **GL_EXT_secondary_color is not offered** (G18): Unreal Tournament's
  renderer looks for it behind `UseVertexSpecular` and runs without it
  (fog on meshes in a pass of its own). The generators have the second
  colour and its add (Direct3D's specular); gl/ lacks the array and the
  immediate-mode component (the same layout question as the units).
- **The LOD bias and the level-of-detail clamps are the TSC's** (G18):
  a bias beyond 15 either way is 15 (the reported maximum),
  `GL_TEXTURE_MIN_LOD` below 0 is 0 and `GL_TEXTURE_MAX_LOD` above 15 is
  15 (4.8 fixed point). A negative minimum only moves where magnification
  begins, which no scene looks at (the next item). One texture on two
  units with different biases takes two TSC entries. Whether Unreal
  Tournament's `LODBias` and `MaxAnisotropy` settings change its picture
  as they should was not looked at.
- **A texture's levels must share the chain's storage** (G5, G18): with
  `GL_TEXTURE_BASE_LEVEL` above 0 the base level's format must be the
  one the chain was made for (the level that defined it), or the texture
  is incomplete; GL allows any.
- **A GL error is logged once an entry and process** (G18, gl/util.c):
  the second kind of error from the same entry is not seen in the log.
  The census (`GlCensus`, G15) is still not built; each new pixel
  program's stages are logged, which shows a game's environments.
- **Unreal Tournament at 16 bpp needs the desktop's registry mode at
  16 bpp** (G18, docs/compat.md): its OpenGL renderer does not set a
  depth and the game's start puts the registry's mode back. There is no
  tool in `tools/win98` that sets the desktop mode (a one-off in the
  gitignored `tmp/g18/setmode` did it and put 1024x768x32 back).
- **Unreal Tournament's intro fly-by is about a fifth slower with the
  OpenGL renderer than with Direct3D** (G18, docs/compat.md: 189 and
  191 fps against 230 and 219 at 1024x768x32 back to back, load average
  1.2 to 2.3; under more load the numbers moved by a third), and one
  loop takes 76 to 79 s against 64 to 67 s. Neither is explained: not
  profiled (the swap is a copy where Direct3D flips; the renderer draws
  from client arrays). Deus Ex's renderer (the same family) was not
  started; the editor (selection mode, several viewports sharing
  textures) is outside the gates.
- **GL's minification/magnification switch point c** (0.5 when the
  magnification filter is LINEAR and the minification filter
  NEAREST_MIPMAP_*, 3.8.7): what the card does for lambda in (0, 0.5]
  is not measured; the scenes keep away from it.
- **No game of the plan's first three sets a texture's anisotropy**
  (G10): Wolfenstein 1.0 answers "...ignoring
  GL_EXT_texture_filter_anisotropic" whatever its cvar says (in the VM),
  as the 1.41 source does. The extension is reported and passes its
  scenes; in the games only the tab's forced level reaches it, and the
  extension's per-texture path has not run in a game.
- **Fog in Wolfenstein is judged by screenshots only** (G10): the ICD
  does not log glFog calls, so which maps drew GL_FOG is read from the
  pictures (village1's distance fog; the radial mode's thicker edges
  with `r_ext_NV_fog_dist 1`). The census (`GlCensus`) would say it.
- **Fog is computed per pixel whatever GL_FOG_HINT says** (GL_NICEST's
  choice; G10): GL_FASTEST would allow the factor per vertex, which costs
  the pixel program three or four instructions less. Not timed; the
  hint is kept and a mode not followed is logged once a target.
- **GL_NV_fog_distance's default is EYE_PLANE_ABSOLUTE_NV** (G10, GL
  1.1's |z_eye|, Mesa's default; the extension leaves it to the
  implementation and calls EYE_RADIAL_NV the ideal). Wolfenstein sets the
  mode itself (`r_nv_fogdist_mode`, default GL_EYE_RADIAL_NV) when it
  uses the extension. EYE_RADIAL_NV is computed per vertex and
  interpolated, which the extension allows: on large polygons near the
  eye the distance in a polygon's middle is too large (the scene draws
  in 4 x 4 pixel quads, where the difference is below a step).
- **GL_FOG_INDEX** is kept for glGet and used by nothing (no
  colour-index pixel format). GL_FOG_COORDINATE_SOURCE_EXT is refused
  (no GL_EXT_fog_coord).
- **Anisotropy on a point minification is left at 1** (G10, gl/tex.c
  `aniso_of`, the HAL's `texmap_sampler` rule): a texture with
  GL_NEAREST or GL_NEAREST_MIPMAP_* and GL_TEXTURE_MAX_ANISOTROPY_EXT
  above 1 samples isotropically, and the tab's forced level leaves it
  too. The extension's "should" allows it; what the G92 does with
  MIN_FILTER_NEAREST and the anisotropy bits is not measured. The forced
  level reaches gl/ through `gl_os.aniso` once a batch (gl32: at most
  every 250 ms, as nv50hal.dll).
- **The HAL's table fog takes |z| or |w| per vertex** (shader/frontend
  ffvs.c `gen_fog`, FFVS_FOG_DEPTH, unchanged by G10): a triangle that
  crosses w = 0 or z = 0 before the near plane cuts it gets the
  interpolation of the vertices' absolute values where it is cut, too
  much fog near the eye (Mesa's issue 15407 for GL, fixed there by the
  absolute value per fragment, which G10 gave OpenGL: `ffps_key.fog_abs`).
  Whether Windows drivers of the GeForce 8 do the same for Direct3D is
  not known (Wine's `fog_special_test` measures |z| only for whole
  triangles behind the eye); no Direct3D game is known to show it.
  Changing it would change Direct3D's programs (test_ffkeys' digest).
- **Every texture upload waits for the 3D pipeline** (GRAPH_SERIALIZE
  before the 2D copy, so a queued draw samples the old texels, and the
  cache flush before the next textured draw). Not timed: Quake 2's
  dynamic lightmaps are many small glTexSubImage2D calls a frame (G6's
  Quake 2 runs show whether it matters).
- **The default texture (name 0) is each context's own**, also when
  contexts share their names (the later GL specifications' rule); GL
  1.1 does not say.
- **Pixel store**: alignment only; row lengths and skips are refused
  (GL_INVALID_OPERATION, logged) until G19.
- **One GL thread at a time** (G2, gl32/icd.c): the current context is
  process-wide in gl/ and the generator emits one set of entry points;
  the plan's second table for a second thread (4.7) is not built. A
  `DrvSetContext` from a second thread while another thread's context is
  current is refused and logged. The plan's games render from one
  thread; `gltest` has no second-thread case yet.
- **`DrvShareLists` shares texture names only** (G5): it refuses a
  second context that has texture names of its own; there are no display
  lists. Unreal Tournament calls `wglShareLists` between its viewports
  (G17).
- **The swap copies the whole client rectangle** (G2): no clipping to
  the visible region (a covering window is painted over until it
  repaints), no vsync, no swap interval; G6 and G7. A window dragged
  partly off the screen is clipped to the screen.
- **Drawables of a destroyed window** stay until the next context is
  made or deleted, or the last context goes (the ICD is not told of a
  window's end; it looks with `IsWindow` then).
- **OPENGL32.DLL asks nv50.drv twice (`QUERYESCSUPPORT`,
  `OPENGL_GETINFO`) before every pixel-format call** on a window without
  an ICD format (docs/ddi/runtime.md 15a): Quake III's format scan is a
  few dozen calls into the 16-bit driver at start-up; not timed.
- **Points and lines of one pixel only** (caps.c's ranges, the scenes
  `basic/points`, `basic/lines`); POINT_SMOOTH and LINE_SMOOTH reach the
  hardware untested.
- **What the games call is not known yet** (G15, 2026-11-15): the strings
  of Wolfenstein and the three Unreal-engine renderers name all 336 GL
  1.1 entries (they bind the whole table; Wolfenstein's runs in the VM,
  G10, called no stub on the paths they took); the in-guest census
  (`GlCensus`, opengl-plan.md 5.3) that logs what is asked and called is
  not built. Until it runs, two readings of the strings are inferences:
  that the UT2003 demo's renderer binds `glDrawRangeElements` in the group
  of `GL_EXT_bgra` (and so refuses to run when `wglGetProcAddress` answers
  NULL for it), and that Unreal Tournament's 2002 renderer no longer reads
  `OpenGlDrv.ini`'s per-renderer sections.
- **The swap's vsync wait misses blanks when the poll loses the
  processor** (G7, 2026-11-16): the copy goes out in the display's
  blank, which the ICD finds by polling the line counter; natively with
  the picture scaled to the sink's height the blank is 35 of 1235 lines
  (0.47 ms). On a quiet host Quake 2 with `gl_swapinterval 1` runs at
  60.1 fps and `gltest swap:interval` at 59.95; with compilers running
  on the host one Quake 2 run made 40.5 fps (279 of 883 blanks missed:
  nv50gl.dll's statistics line counts them) and one `gltest` run 58.01.
  Not measured on the i3, where nothing takes the processor from the
  guest. If it shows there: copy when the raster is in the picture's
  first lines too (a tear at the top instead of a frame late), or a
  vertical-blank interrupt in the VxD.
- **Tearing has not been looked at**: with a wait the copy is queued in
  the blank and a 1024x768 copy is short against it, so no tear is
  expected; without a wait the copy lands anywhere (a copy cannot be
  latched as a flip is). No test can see either: gldemo draws a bar that
  crosses the picture once a second for the owner's eyes or the webcam.
- **A resize shows one frame at the old size** (G6): nothing tells the
  ICD of a resize, it looks after every swap. A check at glViewport or
  glClear would cost a USER call there.
- **`wglSwapIntervalEXT` sets no last error** for a negative interval
  (gl/ has no OS call; the extension asks for ERROR_INVALID_DATA), and
  there is no `wglGetExtensionsStringEXT`/`ARB`: the name stands in
  `GL_EXTENSIONS`, where Quake 2 and Quake III look.
- **The swap interval's default is 1** (the extension's): under the
  driver setting "application" a GL program that never calls
  `wglSwapIntervalEXT` is held to the refresh rate; Direct3D programs
  under the same setting are not unless they ask. The owner's VM runs
  with the setting "off".
- **Quake 2 on a 16-bpp desktop in a window, and its window moved by
  hand**, were not run (G6; full screen at 16 bpp and `gltest`'s window
  cases at 16 bpp were). Quake 2 is in the VM as `C:\Q2` (copied through
  nvagent, without the videos), not on the games disk; it wants its CD
  (`tmp/iso/quake2.iso` put into the drive with the monitor's `change
  ide1-cd1`).
- **Vertex arrays (G8), what is not done**: edge flags (the array is
  recorded, glEdgeFlag a stub; polygon modes show every edge), the index
  array (no colour-index formats); 4-component positions are divided by
  w per vertex on the CPU (glVertex4's caveat; texture coordinates'
  q is divided per fragment since G21); glDrawRangeElements trusts its range (an index outside reads
  zeros; GL: undefined). Not timed: the copy of every unlocked array at
  every draw (Quake III's colours and coordinates), the index range scan,
  a draw under a lock copying the unlocked arrays from the lock's first
  element. A draw whose copies exceed 3 MiB is drawn in the immediate
  layout in pieces (logged once); no game is known to draw that much at
  once.
- **A Glide DLL takes Wolfenstein away from the ICD**: with `Glide3X` or
  `Glide2X` loadable (a Glide wrapper installed on the test machine) the
  game loads its own WickedGL driver from `gl/` instead of `opengl32`
  unless `r_glIgnoreWicked3D` is 1 (compat.md).
- **Forced FSAA (G11), what is not done**: forcing only: no pixel format
  with samples, no `GL_ARB_multisample` or `WGL_ARB_pixel_format`, no
  `GL_MULTISAMPLE` switch for a program to turn it off (none of the
  plan's games asks). The swap resolves into the drawable's
  single-sampled buffer and copies that to the window: one pass more
  than a resolve straight into the visible rectangles would take (the
  copy is 0.37 ms a frame at 1024x768x32 on card B, about 5 % of Quake
  III's frame at 4x; the 8x resolve itself 1.86 ms, docs/hw/3d.md). The
  depth buffer is Z32_S8_X24 under every pixel format, 8 bytes a sample
  at 4x and 8x also where the format has no stencil (Z32_FLOAT would be
  4; the HAL picks by the application's format). A changed setting
  reaches a live window only at its next size.
  `glCopyTexImage2D` and
  `glCopyTexSubImage2D` are stubs; when they come they need the resolve
  first, as `glReadPixels` has it. POINT_SMOOTH, LINE_SMOOTH and points
  or lines wider than 1 are not judged under a forced level (the D3D
  point rule is measured at size 1 only). The VRAM check counts the
  buffer objects that exist (DirectDraw's surfaces still to come are not
  held back) and keeps 128 MB for textures, a guess; its fallback ran on
  the host only (on the 1 GB card the largest case, 1600x1200x32 at 8x,
  198 MB, fits). The tab's cost line under the FSAA box is Direct3D's
  (two back buffers and Z, `nv50_fsaa_cost`); a GL window takes one
  multisampled colour buffer, its single-sampled picture and Z
  (docs/hw/3d.md). Not run on the i3.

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
- **The null-modem link** for the bare-metal PC is untried
  (`docs/environment.md`).
