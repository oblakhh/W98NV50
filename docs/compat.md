# Applications: what each one does and needs

One section per application W98NV50 has run or analysed: its state,
what was measured, what the application does that mattered to the
driver, and the bugs that are its own. It is the knowledge base for
anyone who runs a game or benchmark on the driver, chases a defect in
one, or wants to know why the driver does something an application
needs. The test-run list (what each title needs, how to handle it in a
run) is [tests/games.md](../tests/games.md), the SDK sample tables are
[tests/sdk/README.md](../tests/sdk/README.md), how the runtime itself
behaves is [ddi/runtime.md](ddi/runtime.md), and the hardware is in
[hw/](hw/). Open items about applications are tracked in
[open-points.md](open-points.md), section "Applications".

Conventions. Each title's section opens with a **State** line: what
runs, on which setup, with the date of the evidence. Evidence in
parentheses names the method and the date. Captures, frame dumps, logs
and scripts kept outside the repository are marked "(not in the
repository)". All runs are on Windows 98 SE with the DirectX 9.0c
runtime in the reference VM (QEMU/KVM, card B passed through since
2026-11-14, card A before) unless a section says otherwise. "The test
PC" is the bare-metal PC with card A
([reference-setup.md](reference-setup.md)). "Judged by eye" means a
person watched the picture on a monitor or the capture device, as the
phase gates require ([gates.md](gates.md)). Superseded results are in
the archive: the scores by build in
[history/benchmarks-2026-11.md](history/benchmarks-2026-11.md), the
OpenGL programs' runs level by level in
[history/opengl-runs-2026-11.md](history/opengl-runs-2026-11.md).

## How applications are run and judged

- **Judged by**: photos of the card's monitor (the earliest runs, until
  2026-11-06), frames read out of VRAM through BAR1 with
  `tools/vm/fbdump.py`, frames of the capture device
  (`tools/vm/capshot.py`), a person watching on a monitor (the gates),
  and the project's test tools (ddtest, d3dtest, d3d8test, gammatest)
  that compare against DirectDraw's emulation, the RGB device or
  computed pictures.
- **Input**: DirectInput games do not see `keybd_event`/`mouse_event`
  (runtime.md §14). They are driven with QEMU's `sendkey` (held keys:
  `sendkey KEY 200`) or RCAGENT's `--vxd` path through rcinput.vxd
  (`docs/environment.md` 5.17). QEMU's PS/2 mouse needs `mouse_set 2`
  once per VM start, or clicks land at the USB tablet's position (top
  left): seen in Dink Smallwood's menu (2026-11-02), UT2003's menus and
  3DMark2000's resolution list (2026-11-07), not the driver.
- **Benchmarks move with the host's load.** The game tests are CPU-bound
  in the single-vCPU guest and move by 5 to 12 % with a capture viewer
  window and a remote desktop running. Builds are compared back to back
  on a quiet host ([environment.md](environment.md) 5.19 has the
  measurement and the checklist). The host shows about 20 % system time
  with QEMU at 100 % of a core.
- **The guest's clocks run 3.8 % slow under load** (runtime.md §15), so
  frame counters inside the guest read high (Donuts showed 62 at 60 Hz).
- **Vsync**: with the driver's vsync at "application" (the default)
  every game test of 3DMark2001 runs at the refresh and the score says
  nothing about the card ([3DMark2001 SE](#3dmark2001-se)). DX8 games
  present at the interval they ask for (2026-11-15, runtime.md §4).
  Scores dated before 2026-11-08 were taken with every flip waiting for
  the vertical blank.
- **Clocks**: the card runs at the VBIOS's boot clocks, not NVIDIA's 3D
  level, and every fill-rate number here is bounded by that
  ([hw/card.md](hw/card.md) "Clocks", reclocking out of scope:
  [design.md](design.md)).

## Overview

| Application | API (ContextCreate interface) | State | Section |
| --- | --- | --- | --- |
| 3DMark99 | not recorded | not run | [3DMark99](#3dmark99) |
| 3DMark2000 v1.1 | DX7 | runs, all 20 tests | [3DMark2000](#3dmark2000-v11) |
| 3DMark2001 SE | DX8.1 (4) | runs, all 17 tests (21 in the Pro edition) | [3DMark2001 SE](#3dmark2001-se) |
| 3DMark03, Far Cry, Half-Life 2, 3DMark05/06 | DX9 | out of scope | [DX9 titles](#dx9-titles) |
| Deus Ex v1.112fm | DX7 (3), OpenGL | runs with both renderers. Its OpenGL renderer faults on a `GL_EXTENSIONS` of 1000 to 1023 bytes | [Deus Ex](#deus-ex-v1112fm) |
| Dink Smallwood 1.08 | DirectDraw | runs | [Dink Smallwood](#dink-smallwood-108) |
| Max Payne v1.05 | DX8 (4) | runs | [Max Payne](#max-payne-v105) |
| Max Payne 2 v1.01 | DX8-level device | runs with shaders | [Max Payne 2](#max-payne-2-v101) |
| Motorhead (patch p3.1) | DX5 (1) | runs | [Motorhead](#motorhead) |
| The Neverhood | DirectDraw | its intro runs on the test PC | [The Neverhood](#the-neverhood) |
| Quake 2 3.14 (the 3.20 executable on the test PC) | OpenGL | runs in the VM and on the test PC, gates 8.1 and 8.2 passed. Its particles are attenuated points at GL 1.4.0 | [Quake 2](#quake-2) |
| Quake III Arena 1.11 and 1.32 | OpenGL | runs in the VM and on the test PC, gate 8.3 passed | [Quake III Arena](#quake-iii-arena-111-and-132) |
| Return to Castle Wolfenstein 1.0 | OpenGL | runs in the VM and on the test PC, gate 8.4 passed. The `checkpoint` timedemo needs the multiplayer patch | [Return to Castle Wolfenstein](#return-to-castle-wolfenstein-10) |
| Sega Bass Fishing | DX6 per the trace (3) | runs | [Sega Bass Fishing](#sega-bass-fishing) |
| Star Wars: Shadows of the Empire demo | Direct3D (0), execute buffers | plays in the VM and on the test PC: the Battle of Hoth level whole at 58-60 fps, its font right. Asks for no fog | [Shadows of the Empire](#star-wars-shadows-of-the-empire-demo) |
| Thief: The Dark Project demo | DX6 (2) | runs: its menu on the test PC, Lord Bafford's Manor in the VM. Asks for no fog | [Thief](#thief-the-dark-project-demo) |
| Unreal Tournament GOTY (436) | DX6/7, OpenGL | runs with both renderers, gate 8.7 passed with the game's own flicker. Its OpenGL renderer faults on a `GL_EXTENSIONS` of 1000 to 1023 bytes | [Unreal Tournament](#unreal-tournament-goty) |
| UT2003 demo v2206 | DX8.1 (4), OpenGL | runs with both renderers, gate 8.9 passed. The Direct3D renderer's frame drops are not measured | [UT2003 demo](#unreal-tournament-2003-demo-v2206) |
| Serious Sam: The First Encounter and The Second Encounter demos | OpenGL | reach play at GL 1.4.0, gate 8.8 passed. The revolver's flash and the dips are not drawing defects | [Serious Sam](#the-serious-sam-demos) |
| Jedi Knight II, Elite Force (single player and Holomatch), Soldier of Fortune II, Medal of Honor: Allied Assault, Alice demos | OpenGL | reach play at GL 1.4.0, gate 8.6 passed. Soldier of Fortune II draws antialiased through a 4x pixel format with `r_ext_multisample 4` | [Quake III-engine demos](#the-quake-iii-engine-demos) |
| GLQuake 0.97, Half-Life: Uplink, Unreal's Special Edition demo | OpenGL, none | GLQuake and Half-Life run. Unreal's demo has no OpenGL renderer and is not run | [GLQuake, Half-Life, Unreal](#glquake-half-life-uplink-and-unreal) |
| NeHe OpenGL lessons 1-48 (VC++ builds) | OpenGL | 46 draw, 41 draws its fog at GL 1.4.0, 47 needs `cgGL.dll`, 46 draws antialiased | [NeHe lessons](#the-nehe-lessons) |
| Tribes 2, the ThinkTanks and Marble Blast demos, the IL-2 Sturmovik demo, FlightGear 0.9.8a, the UT2004 demo, utglr 3.4 | OpenGL | each takes its 1.4 path at GL 1.4.0. utglr 3.7 does not load on Windows 98 | [GL 1.4 test programs](#the-gl-14-test-programs) |
| Nine GL 1.4 tech demos | OpenGL | six show their 1.4 feature, two lack runtime DLLs | [GL 1.4 tech demos](#the-gl-14-tech-demos) |
| Duke Nukem 3D (Atomic) | DOS, VBE 2.0 800x600 | runs in a full-screen DOS box on both screens with no wrong frames, 82 % of the frames at 60 a second (the test PC) | [Duke Nukem 3D](#duke-nukem-3d-in-a-full-screen-dos-box) |
| Doom and Doom II | DOS | run in a full-screen DOS box, no defects seen (the test PC) | [Doom and Doom II](#doom-and-doom-ii-in-a-full-screen-dos-box) |
| Comanche 3 | DOS | works, played by hand several times (the test PC) | [Comanche 3](#comanche-3) |
| DX7.0a SDK DirectDraw samples | DirectDraw | all run | [DX7 DirectDraw samples](#directx-70a-sdk-directdraw-samples) |
| DX7.0a SDK Direct3D samples and tutorials | DX7 (3) | all run, two programs' own bugs | [DX7 Direct3D samples](#directx-70a-sdk-direct3d-samples-and-tutorials) |
| DX8.1 SDK Direct3D samples | DX8.1 (4) | all on the HAL but VolumeTexture and RTPatch | [DX8.1 SDK](#directx-81-sdk-direct3d-samples) |
| DX9 SDK samples | DX9 | not run | [DX9 SDK](#directx-9-sdk-samples) |
| Wine's ddraw/d3d8 test suites | DX7/DX8 | not run as suites, cases ported | [Wine tests](#wines-test-suites) |

The titles of the test PC's Start menu, the DOS games among them, and
how each starts there: [The bare-metal runs](#the-bare-metal-runs-on-the-test-pc).
The titles run on the GeForce 8800 GT: [The GeForce 8800 GT in the
reference VM](#the-geforce-8800-gt-in-the-reference-vm), the DOS box
and the DOS games [on the test PC](#the-geforce-8800-gt-in-the-test-pc-the-dos-box-and-dos-games).

## Benchmarks

### 3DMark99

**State: not run.** It comes with QuickInstall's extras and lands on C:
with 3DMark2000 and 3DMark2001 (docs/environment.md 5.3).

### 3DMark2000 v1.1

**State: runs all 20 tests, 20318 3DMarks at the default benchmark with
vsync off, every test right by eye** (the reference VM, 2026-11-07 and
2026-11-09). Installed from QuickInstall's `extras/Tools/3DMARK00.exe`
(the free edition: "Purchase Later" at the registration step). The
install wrote about 1 MB a minute with the guest's IDE disk in PIO
mode (environment.md 5.18).

| Setup | 3DMarks | Evidence |
| --- | --- | --- |
| The reference VM, default benchmark (1024x768x16, 16-bit textures and Z, triple buffering, hardware T&L), vsync off | **20318**, and exit without a fault | the screen read with `fbdump.py`, 2026-11-09 |
| The same with every flip waiting for the vertical blank | 4305 to 4320 | 2026-11-03 to 2026-11-06 |
| The reference VM, the GeForce 8800 GT, the default benchmark, vsync off | **21801** | the score window by GDI screenshot, 2026-12-12 |

The per-test figures on record are of the runs with vsync (read off
photos, all at the 60 Hz refresh). They and the scores by build are in
[history/benchmarks-2026-11.md](history/benchmarks-2026-11.md).

What it does that mattered:

- **A full-screen Blt from system memory onto the back buffer.** With
  `DDCAPS_CANBLTSYSMEM` advertised the runtime does not fall back to its
  emulation for a Blt the HAL declines. 3DMark2000 got
  `DDERR_UNSUPPORTED` and stopped (2026-11-03). The HAL does every plain
  same-format SRCCOPY from system memory onto video memory since.
- **More than 4096 surface handles at once** in its texture tests (mip
  levels count). The HAL's table overflowed from halfway through the
  benchmark ("CreateSurfaceEx: handle table full" 698 times, and the gate
  runs before had the same table, so textures may have been missing
  unnoticed), because a release names only the top surface and
  video-memory surfaces get no release at all. Fixed 2026-11-06: entries
  are freed with their top surface and on DestroySurface, each test ends
  with 7 entries, and the table has 16384.
- **The monks' vertex spikes in Adventure** (seen on the monitor,
  2026-11-03): in some frames some of the monks' triangles stretched to
  the edge of the screen. Not the indices (a scan for draws referencing
  more vertices than `dwVertexLength` never fired). The HAL rewrote its
  vertex ring in place without `VERTEX_ARRAY_FLUSH`, and the G92's vertex
  fetch keeps data across draws. Fixed with a flush after every copy into
  the ring, confirmed on the monitor.
- **The triple-buffered chain's render-target handles cycle 1, 2, 3** in
  SETRENDERTARGET (runtime.md §2).
- **DDHELP after exit**: after 3DMark2000 exited, DDHELP faulted in the
  HAL's `clear_entry` reading a surface copy at 006a5e70 in 3DMark2000's
  private heap (2026-11-09, `_clear_entry+0x85`). Fixed by checking the
  owner before reading a copy.
- **Its caps list** shows range fog, edge antialiasing and FSAA "No".
- **Thermal load**: the GPU read 41-42 C under 3DMark2000 at 73 % fan and
  peaked at 48 C at 27 % (2026-11-06, `docs/hw/card.md`).
- **On the VBE path** (before native modesetting) a run (4305) was
  followed by the VBIOS refusing 4F02 for 1024x768 (AX 014F) while
  800x600 still set, and Windows stayed in 3DMark's mode (2026-11-06,
  `docs/hw/display.md`).
- **Its CPU test reports that it cannot run.** The message has not been
  read. The VM's CPU (`-cpu pentium3,+sse2`) has SSE and 98 SE enables it.
- **Not run**: the Image Quality tests (0 of 2 in the default run) and
  runs at 32 bpp or another resolution. Both are tracked in
  [open-points.md](open-points.md).

### 3DMark2001 SE

**State: runs every test. 23381 and 23370 3DMarks in the reference VM
(card B, 2026-11-18), 19981 on the test PC (card A, 2026-11-18, gate
8.5), 23060 on the test PC's present board (card A, 2026-12-12), 26250 in
the reference VM and 27013 on the test PC on the GeForce 8800 GT
(2026-12-12).**
Installed from QuickInstall's extras. Default benchmark,
1024x768x32, D3D hardware T&L, vsync off and no frame limit unless noted.

#### Scores

| Setup | 3DMarks | Evidence |
| --- | --- | --- |
| The reference VM, card B, quiet host | **23381, 23370** | one boot a run, `SHOT=fb`, 2026-11-18 |
| The test PC, card A (VBIOS 62.92.89.00.07), Windows 98 SE with DirectX 9.0a, desktop 1024x768x32 centred on the capture device's 1920x1080 at 60 Hz, all 21 tests of the Pro edition | **19981, 19981** | two runs back to back, gate 8.5, 2026-11-18. 20395 on 2026-11-15 before the PC's Windows changed ("The test PC's 2 %" below) |
| The test PC on its present board (Core i5-3470, [reference-setup.md](reference-setup.md) 4), card A, the build that names the board ([testing.md](testing.md) "On card A in the test PC"), desktop 1024x768x32, all 21 tests of the Pro edition | **23060** | one run, measured with 3DMark's own score and details windows through RCAGENT on the test PC, card A, 2026-12-12 |
| The test PC on its present board, the GeForce 8800 GT in card A's place, the same build, settings and tests | **27013** | one run right after card A's, measured the same way on the test PC, 2026-12-12 |
| The same PC, card and settings, a build with ZBIAS's slope factor on DX7 and DX8 contexts only (the HAL's rule), and one with factor 0 on every interface | **26857**, 26744 with factor 0 | one run each, one boot each, back to back, measured the same way on the test PC, 2026-12-13 ("ZBIAS's slope factor" below) |
| The reference VM, forced FSAA, transparency antialiasing off | 4x **12466, 12450**, 8x **8589, 8576** | 2026-12-02, [Transparency antialiasing](#transparency-antialiasing) |
| The reference VM, the driver's vsync at "application" (the default) | 6589 | every game test at the 60 Hz refresh, useless for comparisons (2026-11-09) |
| The reference VM, the GeForce 8800 GT (VBIOS 62.92.12.00.04, boot clocks 399.6 / 810 / 499.5 MHz) | **26250** | one run, `run3dm.sh` with the capture device, 2026-12-12. 19745 with the VBIOS's thermal divider on, before the driver set its polarity ([hw/card.md](hw/card.md) "The halved core clock") |

The latest per-test figures (fps unless named: game tests low / high
detail, fill rate single / multi texturing in MTexels/s, high polygon
count 1 / 8 lights in MTriangles/s, point sprites in MSprites/s):

| Test | The reference VM, card B (23432, 2026-11-15) | The test PC (20395, 2026-11-15) | The test PC, run 1 / run 2 (2026-11-18) | The reference VM, the 8800 GT (26250, 2026-12-12) | The test PC's present board, card A (23060, 2026-12-12) | The test PC's present board, the 8800 GT (27013, 2026-12-12) |
| --- | --- | --- | --- | --- | --- | --- |
| Car Chase | 325.0 / 157.6 | 309.0 / 123.7 | 306.6 / 118.9, 302.0 / 116.3 | 375.4 / 161.9 | 323.0 / 152.0 | 378.4 / 161.7 |
| Dragothic | 332.0 / 189.6 | 287.5 / 153.2 | 282.1 / 147.6, 285.2 / 149.1 | 377.4 / 196.8 | 327.3 / 185.3 | 393.6 / 212.6 |
| Lobby | 335.8 / 189.6 | 310.7 / 157.0 | 306.7 / 152.2, 307.8 / 153.6 | 401.6 / 208.4 | 331.1 / 187.8 | 407.3 / 215.3 |
| Nature | 138.4 | 132.3 | 132.8, 132.7 | 168.3 | 137.1 | 171.4 |
| Fill rate | 3039.9 / 13522.5 | 2960 / 13544 | 2993 / 13595, 2972 / 13532 | 3508.1 / 12663.4 | 2989.9 / 13521.9 | 3506.6 / 12683.6 |
| High polygon count | 143.9 / 81.5 | 139.1 / 81.3 | 138.1 / 81.3, 136.5 / 81.2 | 158.1 / 76.6 | 147.5 / 81.7 | 162.8 / 76.2 |
| EMBM | 539.2 | 527.1 | 531.3, 533.6 | 694.2 | 533.6 | 696.5 |
| DOT3 | 279.7 | 272.2 | 273.6, 275.5 | 347.3 | 275.9 | 350.2 |
| Vertex Shader | 303.2 | 293.9 | 291.2, 286.9 | 381.3 | 302.6 | 376.7 |
| Pixel Shader | 670.4 | 651.6 | 652.6, 650.0 | 811.2 | 664.0 | 776.3 |
| Advanced Pixel Shader | 280.4 | 274.5 | 276.5, 277.2 | 331.8 | 277.3 | 332.4 |
| Point sprites | 36.5 | 36.9 | 37.3, 37.3 | 57.2 | 37.3 | 59.6 |

- **The 8800 GT against card B** (26250 against 23432, both in the
  reference VM). The 8800 GT has 7 of 8 TPCs at card B's core and
  shader clocks and a 25 % faster memory clock ([hw/card.md](hw/card.md)
  "The GeForce 8800 GT"). Multi-texturing fill and the high polygon
  count with 8 lights run at 94 % of card B's, single-texturing fill at
  115 % and the high polygon count with 1 light at 110 %. The game tests
  run at 103-122 %, the shader tests at 118-129 %. Point sprites run at
  157 %, more than the memory clock explains. Card B's column is from
  2026-11-15, so these ratios include four weeks of driver changes. The
  two cards back to back are on the test PC (below).
- **The 8800 GT with the VBIOS's thermal divider on** (19745): fill rate
  1787.9 / 6690.7 MTexels/s and high polygon count 90.9 / 39.9
  MTriangles/s, about half of card B's, the shader tests at 78-92 %
  (2026-12-12, [hw/card.md](hw/card.md) "The halved core clock").
- **The 8800 GT against card A on the test PC** (27013 against 23060,
  117 %: one PC, one build, the cards swapped between two runs on
  2026-12-12). Multi-texturing fill and the high polygon count with 8
  lights fall to 94 and 93 % of card A's: the work of the texture units
  and the shader cores, which the 8800 GT has in 7 of 8 TPCs at the same
  core and shader clocks. Single-texturing fill rises to 117 %, the
  polygon count with 1 light to 110 %, the shader and bump mapping tests
  to 117-131 % and the game tests to 106-125 % (low detail 117-123 %,
  high detail 106-115 %, Nature 125 %). That follows the memory clock,
  499.5 against 399.6 MHz, 25 % more bandwidth ([hw/card.md](hw/card.md)
  "The GeForce 8800 GT"). Point sprites run at 160 %, more than the
  memory clock explains, as in the reference VM. The 8800 GT's GPU reads
  55 C idle before the run and 72 C right after it, with its fan as the
  VBIOS sets it (`NVSET fan`). Its driver log has no `[E]`, FAULT or
  timeout line, its one `[W]` line the fan the driver does not drive.
- **ZBIAS's slope factor** (the test PC, the 8800 GT, 2026-12-13, its
  row of the scores table). With the factor on DX7 and DX8 contexts
  Lobby runs at 401.4 fps in low and 214.6 in high detail. With factor
  0 the driver log's flip counts give the same rates within 0.6 % (517
  and 270 flips a second in each test's first 3000 frames, against 517
  and 272), and every test's count of draw tokens is within 1.3 % of
  the other build's. Lobby's bullet holes, and in high detail the
  plaster patches, show alike in the capture frames of both builds,
  with no flicker or missing patch seen. Neither log has a warning,
  error, FAULT or timeout line. The core clock stays undivided (0x20048
  reads `000000ff` before and after each run, the GPU 65 to 80 C,
  `REGPEEK`). With FSAA forced in the driver's settings, Lobby ran at
  135 and 80 fps on the same PC and build (one run the same day):
  forced FSAA is what costs such a drop ([FSAA](#fsaa)).
- **The test PC's present board** (23060 against 19981 on the previous
  one, card A both times) lifts the game tests by 3 to 28 %, most in
  high detail (Car Chase high 152.0 against 118.9 fps). Fill rate, the
  8-light polygon count, the bump mapping and pixel shader tests and
  point sprites stay within 2 % of the previous board's, the 1-light
  polygon count and the vertex shader test gain 7 and 4 %. The
  driver log of the run has no error, warning, FAULT or timeout line
  (measured with `NVLOG` on the test PC, card A, 2026-12-12).
- **Against the VM** the test PC's GPU-bound tests are within 1-5 %
  (card B and card A at the same boot clocks). The CPU-bound game tests
  are lower: the test PC's CPU on its previous board is slower than the
  reference host's ([reference-setup.md](reference-setup.md) 4).
  Card B against card A in the VM, run by run, is within 1-3 %, as two
  boards at the same clocks should be ([hw/card.md](hw/card.md) "Board
  variants", 2026-11-14).
- **The driver logs** of the test PC's runs (9248, 9157, 10656 and 8929
  lines) have no error, warning, FAULT, timeout or GL error line.
- **Host load** moves the game tests by 5-12 % in the VM, and the
  comparisons are made on a quiet host ([environment.md](environment.md)
  5.19, measured on this benchmark). `tools/vm/run3dm.sh` sets vsync off
  and no frame limit itself: a run that scored 3299 had vsync at
  "application" with a 30 fps limit left in the registry by an
  interrupted settings sweep (every chain logged `frame limit 30 fps`,
  2026-11-15).
- **What the HAL's features cost here**, each measured A/B in one boot
  on a quiet host: the HAL lock -0.05 % (inside the 0.5 % spread between
  runs, about 0.69 million acquisitions a run, none waited), the
  structured-exception frame -0.21 % (its own cost 4.2 ns an entry, what
  makes the rest of the 0.2 % is not settled), the SSE2 build of the HAL
  +1.2 % against x87, the hardware point sprites 35.8 MSprites/s
  against 12.0 (2026-11-09 and 2026-11-14). The series:
  [history/benchmarks-2026-11.md](history/benchmarks-2026-11.md).

#### The test PC's 2 % (ours in part, fixed)

The test PC scored 2.0 % less on 2026-11-18 than on 2026-11-15, the
GPU-bound tests the same or higher, the CPU-bound game tests 2 to 6 %
lower in high detail. Between the two runs both the driver (the OpenGL
texture layout through `pushbuf/g3d_tex`, the flat-shading fix, the
GPU-copy budget and BAR3 changes, the ICD installed beside the HAL) and
the PC's Windows (other device drivers and a resident DOS program not
related to this driver) had changed. Told apart in the VM (card B, quiet
host, one boot a run, the two builds alternating, 2026-11-18): the
newer build scored 0.4 % less (23184 against 23283 on average), 1 to
1.4 % in the high-detail game tests, the rest unchanged. The driver's
share is therefore about 0.4 %, the rest is the PC (the BIOS at its
defaults, EIST and C1E possibly on: INSTALL.md).

The cause, from the HAL's profile per frame: `prog` +15 to +30 % and
`prep` +10 to +16 % in every test, with the same draws and program
binds. The fixed-function keys had grown with OpenGL's fields (ffvs_key
68 to 104 bytes, ffps_key 104 to 140), which `get_prog` hashed byte by
byte and looked up in its 160-entry table at every draw. It compares
the key with the program found last first since: Car Chase high `prog`
106.4 us a frame against 160.7, 23381 and 23370 3DMarks. Scripts and
screenshots are not in the repository.

#### What it does that mattered

- **It numbers lights freely, above 31**, more of them in high detail. A
  HAL that dropped light numbers from 32 up left Dragothic's rider, the
  High Polygon Count creatures and the EMBM creature black and Car Chase
  high detail too dark (by eye, 2026-11-07). The HAL keeps 128 light
  slots keyed by the application's index.
- **Nature needs Q8W8V8U8** (512x512, 3 levels) for its lake: a ps 1.0
  `texm3x3vspec` water shader behind the fixed-function vertex shader,
  FVF 0xA80442 (three 4D texture coordinate sets carrying the tangent
  frame and the eye vector). Without the format: "device does not support
  bump normal maps". A system-memory Blt and TEXBLT then copied the map
  as DXT blocks (any FourCC was taken as compressed, and only the first
  texel row arrived): horizontal block garbage on the lake. Fixed
  2026-11-07, as was fog behind a pixel shader, which missed the distance
  haze before. The lake is rippled water reflecting the shore and the
  trees at 60 fps (frames of 2026-11-07, not in the repository), and
  Nature is right by eye on the monitor (2026-11-08).
- **No state blocks, no vertex declarations.** On a driver without
  vertex shaders its shader tests run on software vertex processing (the
  runtime's shader, 58.2 fps, 2026-11-07).
- **One context per test**, so the HAL's per-context profile is one
  test's total.
- **"DestroySurface entered while DrawPrimitives2 is inside"**
  (2026-11-07): the cleanup after 3DMark2001 died inside DrawPrimitives2
  (the 280-character log line), not two live processes
  (docs/ddi/runtime.md §5).
- **Load figures from the profile**: 258 kicks a frame in one test, up to
  17 pushbuffer waits a frame in Lobby, 0.1 Lock calls a frame (its DX8
  vertex buffers live in the runtime's system memory). The old linear
  handle lookup compared 473k entries a frame in Car Chase.
- **A log line of 280 characters** hung the fill-rate test once (guest
  CPU in a ring-0 page-fault loop with a constant CR2): `wvsprintf` wrote
  past a 256-byte buffer (fixed 2026-11-07, runtime.md §10).
- **The vertex-shader crowd, Car Chase, Dragothic, Lobby, fill rate,
  polygons and DOT3** were judged from fbdump frames every 12 s
  (2026-11-07), then by eye on the monitor (2026-11-07, 2026-11-08), also
  with the driver tab's frame-limit slider moved (2026-11-10).

#### Advanced Pixel Shader: flashing blocks on the water (ours, fixed)

- **Symptom** (seen on the monitor, 1:1 dumps of both flip buffers,
  2026-11-08): small white or black boxes (about 8x2 or 10x3 pixels)
  flashing on the water in single frames, in about 20 % of frames. They
  were groups of 2x2 quads of at most 32 pixels (staircases along the
  water triangles' edges) of a nearly uniform wrong colour, on the water
  only. Nature's ps 1.1 water is clean.
- **The water**: ps 1.4, 87 NV50 instructions, five texture fetches (two
  dependent), ending in `mul r0, r0, c0` with `ld c0[]` the last thing
  the program does. Its textures are DXT5, a 1024x512 render target
  (handle 165, bound to stages 1 and 2 by the first water draw, whose
  vertex shader writes oT2 = c17: probably the other half of one target)
  and a Q8W8V8U8 bump map, every texture single-level.
- **First cause, fixed 2026-11-08**: the HAL re-defined and re-bound its
  constant buffer before every upload, which let the next draw's c0
  reach the water draw still running. Block colours were the
  neighbouring frame's colour times one per-channel factor: (0.62, 0.34,
  0.19) s028a, (0.53, 0.32, 0.22) s016b, (0.50, 0.26, 0.18) s022a, (0.46,
  0.25, 0.13) s008b, (0.60, 0.30, 0.19) s015a, 0 s022b, 0.35 s010b, 1.14
  s026a, 2.4 s016a, (6.3, 4.8, 3.3) s015b.
- **The blocks that stayed** (block/surroundings ratios 0.62/0.25/0.07,
  0.29/0.09/0.05, 0.57/0.30/0.15 ...), counted in 110 frames as blocks of
  2 or more quads: 22 (18 frames) before the constant-buffer change, 20
  (20) after, 18 (16) with the texture cache invalidated after every GPU
  write, 16 (13 of 105) with a flush before every draw: no race between
  draws. Over 351 frames of three runs: 43 clusters of exactly 4 quads, 2
  of 3, 7 of 2, 60 single quads (mostly scene specks in both buffers),
  none of 5 to 8: **a half-warp at a time**, laid out as the rasteriser
  filled it.
- **Second cause, fixed and confirmed 2026-11-08**: the backend placed
  texture register blocks across aligned groups of four ($r1 $r11 $r7
  $r15 $r19), and the G92 waits for a fetch only through the group of its
  first register. With blocks on multiples of 4 ($r4 $r12 $r8 $r16 $r20):
  0 blocks in 110 1:1 frames. With the old placement (PsDebug 0x10): 18
  blocks in 15 of 110 frames. With the CPU-time changes (2026-11-09): no
  flashing blocks (the detector's 4 hits are static scene detail in both
  buffers).
- **The constant uploads do not race the draws** (the test PC, card A,
  2026-11-15): with PsDebug 8 (ps 1.4 programs write c0 as their colour)
  the water of 14 captured frames is one flat colour each, 0 of 94208
  sampled pixels per frame more than 24 levels off the frame's median
  (the colour itself moves between frames: the application sets c0 per
  frame). Together with d3d8test's "ps_1_4: 128 draws, c0 set before
  each", clean in every run, this shows that CB_ADDR/CB_DATA between
  draws, with the four constant buffers bound once, is enough on the
  card.

#### Advanced Pixel Shader: 1-pixel lines at the horizon (not ours)

**3DMark2001's own** (2026-11-09): the same test on a Radeon X800 Pro
(native ps 1.4 path) shows the same lines.

- **What they are**: 1-pixel dark-blue lines (0x323296 whatever is
  around them) in both flip buffers, on rows 306-311, 315-316 and 334, 8
  to 36 rows under the water's far edge (row 298), moving sideways with
  the camera, a deterministic function of the scene time (runs h0, h1000,
  h2000 the same runs at the same pixels in the same samples, 26-35 of
  60).
- **Why** (captures v3/v4 and tools/gapcheck, exact D3D arithmetic,
  top-left rule, snapping 1/256 to 1/4 pixel): the water mesh is open at
  its far edge (7 T-junctions, 134 open edges). The objects drawn after
  it cover most cracks. The rest lie under alpha-tested vegetation
  sprites (DXT5 128x128/256x128 with full mip chains, ALPHAFUNC
  GREATEREQUAL 0x80) whose texture alpha is below the reference there.
  Evaluated with the captured texels and states, D3D's alpha keeps 0 of
  149 fragments at the gap pixels, as ours does.
- **Numbers on the way**: the water's vs 1.1 (298 tokens, 210 NV50
  instructions: 2D value noise from a table in c32..c95) puts vertices
  within 0.001 px of an IEEE single evaluation of the tokens (7 of 2441
  vertices on another 1/256-px point). Its draw is 121 KB (VB 59 of 4339
  vertices, IB 60 of 25662 indices if those are its buffers). Capture
  v3: 28 records, gaps in 7 (records 11-18, 188 px in 40 runs). Later
  draws 9, 10 and 11 (130, 152, 76 triangles) at depth 0.9971-0.9972 in
  front of the water (0.9975) cover 113 of those pixels in the model.
  Without their alpha test the card's gaps fall from 188 to 76 px, with
  depth ALWAYS they stay (189). Those sprites are about 50 x 90 px (rows
  292-383), a 128-texel texture minified 2.7 times (LOD 1.4). Coarser
  snapping does not close the cracks: of the first capture's 19 gap runs
  the model leaves 19 uncovered at 1/256 px, 17 at 1/64, 14 at 1/16. In
  one record four crack pixels (707-710 on row 310) keep the clear colour
  because a background object misses them by 0.21 px.
- Kept from the search: d3d8test's 12 alpha-test scenes (mipmapped DXT1
  and DXT5) as regression tests. The instrumentation (PsDebug
  0x800..0x1000000 experiment bits, the capture, gapcheck) was removed
  again. Captures not in the repository.

#### Loading windows: "10-11 starts a second" (not a stutter)

A per-flip trace (2026-11-10, first 1536 flip events of the first two
chains, vsync off, a digital monitor at 60 Hz): the flip log's window
"600 in 7171 ms, 66 starts written" holds a pause of 4.0 s (4005 and
4006 ms) without any Flip, plus 0.4-0.6 s before the first flips. While
it flips (about 770 a second there) it flips every ~1.3 ms (each Flip
waiting ~1.1 ms in `flip_lead`, 3 HAL entries a frame), the take is seen
within ~1 ms of the take line, and a start is written every 14-17 ms
(GPU wait at the write ~2.5 ms): one per refresh. Title and loading
windows show about 100 fps with ~480 of 600 flips held to two frames
ahead (3-6 starts a second before the lead bound).

#### Vsync off: the stutter in the fill-rate tests (ours, fixed)

With vsync off the fill-rate tests stuttered on the monitor, scores
unchanged (2026-11-09). The flip log showed a bimodal rate of new
display starts: about one per refresh (60/s) or only 4-8/s per 600-flip
window, in windows at about 90-110 flips/s ("600 in 5252 ms ... 18
starts written", one window at 99.8 flips/s and 11.3 starts/s before the
CPU-time changes). DirectDraw flips were fine (ddtest vsync off: about
70 starts/s at 75 Hz). The cause: under "latest wins" the CPU submitted
as many frames per refresh as the 256 KB pushbuffer holds. The fix
(`hal32/flip.c` `flip_lead`, at most two frames ahead): fill rate
multi-texturing at 268 fps with 60 starts a second (16-20 before), 331
of 600 flips held, single-texturing 252 starts for 1168 flips (92 for
1190 before), the game tests 59-60 starts/s with 0 held (Lobby low 474
held in one window, no loss). The score did not move (22979 against
22961, 2026-11-10).

#### FSAA

Forced 4x through the driver's `fsaa` setting (the reference VM,
2026-11-10), per test, with the 1x figures of the quiet-host run of the
same day in parentheses where recorded:

| Test | 4x uncompressed (9259) | 4x colour compressed (10338) | 4x colour and Z (12249) |
| --- | --- | --- | --- |
| Lobby low/high | 104.6/71.6 (333.6/185.7) | 120.7/78.9 | 145.2/98.8 |
| Dragothic high | 89.1 | 96.3 | 111.8 |
| Nature | 49.1 (135.1) | 55.9 | 62.3 |
| Fill rate single/multi | 742.5/4409.1 (2969/13523) | 2266.4/11088.0 | 2305.2/11888.3 |
| High polygon count | 84.1/56.4 (143.2/80.6) | 88.8/58.5 | 96.1/62.5 |
| EBM | 163.5 | 181.6 | 203.5 |
| DOT3 | 87.4 | 100.6 | 114.9 |
| Vertex Shader | 114.1 | 120.2 | 128.7 |
| Pixel Shader | 206.0 | 251.5 | 332.6 |
| Advanced Pixel Shader | 122.2 | 140.2 | 171.3 |
| Point sprites | 14.7 | 15.0 | 15.1 |

- Uncompressed, single texturing is exactly a quarter of 1x: the fill
  test is bound by memory bandwidth ([hw/3d.md](hw/3d.md) "Multisampling"
  and "Compression" have the arithmetic and what compression changes on
  the card). Colour compression gains the game scenes 10-16 %, Z
  compression the rest. 1x on a quiet host is about 23000 for comparison.
- Lobby's frames on the capture device look right (a shot at 105 fps,
  edges smooth. The capture is scaled and JPEG, the pixel tests are the
  evidence).
- No typed VRAM heap is kept for it, and Z stays Z32_FLOAT (decided
  2026-11-10, [history.md](history.md)).
- The current forced 4x and 8x scores, with and without transparency
  antialiasing, are in "Scores" above and
  [Transparency antialiasing](#transparency-antialiasing).

### DX9 titles

**State: out of scope, not run.** Direct3D ends at DX8.1 (vs 1.1, ps
1.1-1.4, [design.md](design.md)). Recorded so the knowledge is not lost:

- **3DMark03**: officially lists Windows 98/SE/ME and runs natively on
  98 SE (Vogons users have scores from 98 SE with GeForce 7800 GTX and
  Radeon X800 cards). Needs shader model 2 (and 1 for some tests).
- **Far Cry 1.3x** (shader model 2 and 3 paths) and **early Half-Life 2
  builds**: both listed 98 SE at release. Whether they run without
  KernelEx is unchecked.
- **3DMark05, 3DMark06**: require Windows 2000/XP. KernelEx is not an
  option here.

## Games

### Deus Ex (v1.112fm)

**State: loads and plays with its Direct3D renderer** (the reference VM,
2026-11-10 and 2026-11-18). **Its OpenGL renderer played a saved game
at GL 1.3.0 and draws its logo at 1.4.0** (the reference VM, card B,
2026-11-23 and 2026-11-27). The Unreal engine 1100, compiled 2001-01-29
(`DEUSEX.log`). D3DDrv is a DX7 renderer (ContextCreate interface 3).

#### Direct3D

- **Slow loads are the VM's disk, not the driver** (2026-11-17): loading
  a saved game copies the save (8 MB here) into `Save\Current`. With the
  guest's IDE disk in PIO mode (about 1 MB a minute,
  [environment.md](environment.md) 5.18) the copy looked like a hang at
  "LOADING" with the music playing, and Windows' write-behind of a
  cached copy made the next minute play at about 10 frames a second (the
  HAL's flip statistics: 600 flips in 58 s). A sampling profile
  (`tools/vm/eipsample.py`) of that minute: 97-99 % of the guest's time
  in ring 0 at one instruction, `rep outsw` in the IDE driver. With the
  guest's disks switched to DMA in Device Manager the loads and the play
  after them are normal (2026-11-18). The HAL kept flipping during the
  load and logged nothing unusual.
- **Saved games load and play** (D3DDrv at 640x480x16, UseDirectSound,
  QEMU's SB16): "NYC - Liberty Island" in under 15 s, playing with HUD,
  inventory and mouse look, "UNATCO Training Course" from the game's own
  menu, 4 of 4 loads (2026-11-10, captures not in the repository). A
  hang left the "Recovery Mode" dialog at the next start ("Run Deus Ex"
  goes on).
- **Gamma**: the game sets its brightness ramp at start (mid-grey 128 to
  161, the intro visibly brighter, 2026-11-10). Killed with the ramp set,
  the identity is back at once. Without a driver ramp its scenes are dark
  (Liberty Island is a night map).
- **Its log** (`DeusEx.log`) is cut at 4096 bytes (never flushed) and
  ends in the D3D caps, so it says nothing about a hang.
- **Steering it headless**: in its 640x480 menus the pointer moves 1.5
  pixels per PS/2 mickey from the top-left corner (vmctl's `click`
  overshoots). The save list takes the arrow keys, the buttons the mouse.

#### The OpenGL renderer

`System/OpenGlDrv.dll` (110592 bytes, linked 2000-12-21, "OpenGL
renderer built: %s %s") is of the same family as Unreal Tournament's
([below](#unreal-tournament-436-the-opengl-renderer)): the same driver
and wgl names, the same extension functions plus `glFogCoordPointerEXT`.
Extensions: `GL_ARB_multitexture`, `GL_ARB_texture_compression`,
`GL_EXT_bgra`, `GL_EXT_compiled_vertex_array`, `GL_EXT_fog_coord`,
`GL_EXT_paletted_texture`, `GL_EXT_secondary_color`,
`GL_EXT_texture_compression_s3tc`, `GL_EXT_texture_env_combine`,
`GL_EXT_texture_filter_anisotropic`. Settings as Unreal Tournament's with
`UseZTrick` and `DoPrecache`, without `LODBias`, `RefreshRate`,
`GammaOffset`, `MaxTMUnits`, `UseFilterSGIS`, `UseVertexSpecular`,
`UsePrecache`. `DeusEx.ini` and `Default.ini` carry the same full
`[OpenGLDrv.OpenGLRenderDevice]` (`UseTNT=1`, `MinDepthBits=16`,
`UseMultiTexture=1`, `UsePalette=1`, `ShareLists=0`, ...): shipped
defaults, not a sign of a run. Beyond Unreal Tournament's renderer it
looks for `GL_EXT_fog_coord` only.

Its runs (the reference VM, card B, 1024x768x32, `INI=` a copy of
`DeusEx.ini` with the OpenGL renderer):

- **GL 1.3.0** (2026-11-23): the logo, the menu, the saved game "NYC -
  Liberty Island" loaded and played. "Device supports" `GL_EXT_bgra`,
  `GL_EXT_texture_env_combine`, `GL_EXT_texture_filter_anisotropic`,
  `GL_EXT_compiled_vertex_array`, `GL_ARB_multitexture`. It asks for the
  same twelve names as Unreal Tournament (`GlLog` = 1), no compressed
  entry, no "Missing function", no GL error.
- **With S3TC** (`UseS3TC=True`): the logo and the intro map (a map named
  on the command line is not taken). "Device supports" adds both
  compression names, and it asks for `glCompressedTexImage2DARB` and
  `glCompressedTexSubImage2DARB`. Its packages are paletted, so nothing
  compressed is uploaded. No GL error.
- **With the multisample pixel formats**: the logo, format 1.
- **GL 1.4.0** (2026-11-27): "Device supports: GL_EXT_fog_coord",
  "GL_EXT_secondary_color". Its logo (the turning mark) makes a pixel
  program with the colour sum. Without `GL_EXT_secondary_color` there is
  none, and six frames of each look alike (capture frames, 2026-11-28).
  It faults at start-up on a `GL_EXTENSIONS` of 1000 to 1023 bytes, as
  Unreal Tournament does ([The `GL_EXTENSIONS` bound of the Unreal
  engine](#the-gl_extensions-bound-of-the-unreal-engine)).
- A fogged level is not captured.

### Dink Smallwood 1.08

**State: runs, played by hand** (the reference VM, 2026-11-02 and
2026-11-08). RTsoft, freeware: `dinksmallwood108.exe` from
dinknetwork.com (sha256
d6be28b01602813df02439d4d2974bd38820dc9ce0ea71da5110fc825a360d8e),
installed with its NSIS installer, started through its DFArc2 front end
with True Color and Windowed off. A DirectDraw game: a 640x480x8 flip
chain with a palette.

- **What runs** (2026-11-02): the title screen (palette, animated
  signpost), the start of the game (Dink's house, fire animation, status
  bar, dialogue text), Dink walking with his mother moving around, the
  in-game menu over the dimmed scene, quitting back to the 1024x768x32
  desktop (mode restored). 600 flips in 10.04 s by the guest's clock
  (59.7 a second), every one seen taken on the line counter, nothing on
  COM1. Windows' idle monitor power-off came as `SwitchToBgnd` during the
  session.
- Its menu ignored clicks until QEMU's PS/2 mouse was made active
  (`mouse_set 2`), not the driver.
- **With the hardware cursor** (2026-11-08) the game's own pointer shows
  and the hardware one is hidden. The palette colours are right on the
  native LUT, in clone mode on both screens, and with the framebuffer at
  VRAM 1 MiB.

### Max Payne (v1.05)

**State: runs, right by eye, also with forced 4x antialiasing and with
the advertised multisample types** (the reference VM, 2026-11-07 and
2026-11-10). DX8, from the games disk, with no OpenGL path: its renderer
is `e2driver/e2_d3d8_driver_mfc.dll` (2026-11-15, [OpenGL in the games
directory](#opengl-in-the-games-directory)). The launcher offers "D3D
Hardware T&L". At 640x480x32 the main menu over its animated 3D
background, New Game and the in-engine intro cutscene look right in
fbdump frames, with no refused DX8 draws in the HAL log (2026-11-07).

### Max Payne 2 (v1.01)

**State: runs with its shaders** (the reference VM, 2026-11-07). German
version. It runs on the DX8-level device. Whether it calls d3d8.dll or
d3d9.dll is not recorded (runtime.md §8): its files name both
(`d3d8.dll` in the renderer `e2driver/e2_d3d8_driver_mfc.dll`, `d3d9.dll`
in `MaxPayne2.exe` and `SysInfo.dll`), and nothing of OpenGL
(2026-11-15).

- With fixed function only: menus, the graphic-novel intro, the
  in-engine cutscene and the first level right on D3D hardware T&L
  (2026-11-07).
- With vertex and pixel shaders offered: the game creates and uses its
  vertex and pixel shaders (logged, all compile). Menus, the comic
  intro, the in-engine cutscene with its blur and the hospital gameplay
  are right in fbdump frames (2026-11-07).

### Motorhead

**State: runs, every light effect, 142 fps at 1600x1200 with vsync
off** (the reference VM, 2026-11-13). Gremlin, 1998, patch p3.1 on E:. A
DX5 application: ContextCreate interface 1. Data track only: an ISO made
from Motorhead.bin, since the CD's 10 audio tracks cannot reach QEMU's
IDE CD drive. Inserting the ISO opens the autorun installer window,
which is left alone.

**Options** live in `E:\Motorhead\Game\MotorHead.CFG` (ScreenDimension,
LensFlares, ZRead On, ...), read at start and written when the game
quits through its menus. LensFlares is On for every measurement below
(the installed file had Off), ScreenDimension is 1600 1200. With
1920x1200 in the option screen and no such driver mode the game says
"Display mode not available" until it is set back. The cars' look is the
game's own CarShading option (Reflection in the installed file).

**Quitting.** It quits through its menus (Esc, Quit to menu, Esc, Yes)
or on `rcremote kill` (WM_CLOSE: the game exits by itself and
DirectDraw puts the desktop's mode back). Killed with a plain
TerminateProcess at a 16-bit screen of its intro, DDHELP cleans up after
it and the desktop comes back at its mode. Killed in its 8-bit main
menu, DDHELP is gone right after it (six times of six, why is not
known): the desktop stays at 640x480x8 with the game's palette and the
screen on the game's last frame until the next mode set (runtime.md §2).
`NVSET mode 1024x768x32` or a restart from the keyboard (Ctrl+Esc, U, R,
Enter) brings the desktop back. The next start runs either way (five
starts right after a kill, the reference VM, 2026-12-04).

**Its menus read DirectInput**: `keybd_event` keys do nothing there,
QEMU's `sendkey` and rcinput.vxd's keys work (the VxD's Down moves the
selection, 2026-11-13). The menus swallow a key during their transition
animations, and Esc in the main menu opens "Exit to windows" with "No
way" chosen, which Left, Right, Up, Down and Y sent by `sendkey` did not
change (2026-12-04).

#### "Crashed the VM on load" (ours, fixed)

Intro videos and the 640x480 menus ran. The quick race's mode set to
1024x768x32 was followed by `ContextCreate: enter: interface 1, dd
933cf970, target 933d05d8, z 933d393c` and (temporary trace) `locals
933d06b0 933d3a14, more 00000003 00000003`: the HAL's branch for
`dwhContext < 3` took the surface local the runtime passes for an
interface object, its `lpGbl` for `lpLcl` and the global's reference
count (3) for `lpSurfMore`. The dereference killed the game's process
inside the callback (DDHELP's `ContextDestroyAll (pid fffd4151)` followed
within 8 ms of `ContextCreate (pid fffd09fd) is inside for 0 ms`). With
DirectDraw's lock held the desktop never repainted: the clock stopped,
Ctrl+Alt+Del did nothing in 30 s, the guest CPU idled in HLT, the VxD
kept logging the cursor and the fan, QEMU was fine. Twice reproduced
(captures not in the repository). The `dd` value equals the local
`DestroyDDLocal` later names: the runtime fills the DX7 structure for
any interface (runtime.md §5). Fixed 2026-11-10.

Then the race rendered untextured: the game names stage 0's texture
with `D3DRENDERSTATE_TEXTUREHANDLE` carrying CreateSurfaceEx handles
(210, 158, 74, 176). With that bound: textured track, walls, sky, signs,
HUD with speed and lap times, the car driven (99 km/h, gear 3), the
pause menu, back to the main menu and a clean exit to Windows
(`DestroyDDLocal`, desktop repainted). About 128 fps in the race and
2300-2500 flips a second in the menus (vsync off). The game's per-frame
Z lock was refused then (`DDERR_CANTLOCKSURFACE`, logged 8 times instead
of 15000).

#### The lights: it reads its Z buffer back every frame (ours, fixed)

Seen on the monitor (2026-11-11): no lens flare at the gantry light, no
hexagons along the flare axis, no tail-light glows. Reproduced in a quick
race on RedRock at 1024x768x32. A per-draw trace of one frame:

1. the sky with ZFUNC ALWAYS at z 0.999 (**the game never clears Z**),
2. 108 untextured INVSRCALPHA/SRCALPHA triangles at the horizon, vertex
   alpha 0xd0-0xff (a faint tint, not the lights),
3. the track and cars (TEXTUREMAPBLEND MODULATE, X8R8G8B8 textures, fog),
4. **a Lock of the Z buffer**: the lens-flare visibility test, reading the
   depth at each light's screen position (the "2D-era clear" guessed on
   2026-11-10 was this),
5. in the next call a group of render states set and undone without a
   draw (TEXTUREHANDLE 0, ALPHABLENDENABLE, SRCBLEND ONE, DESTBLEND ONE,
   ZBIAS 16, TEXTUREMAG/MIN NEAREST, ALPHATESTENABLE with ALPHAFUNC
   GREATER). It still draws nothing with the lock working, presumably a
   light type not on this track. The group leaves ZBIAS 16 set, and
   SRCBLEND and DESTBLEND ONE: every draw after it has ZBIAS 16, the
   next frame's sky too (a per-draw trace on the test PC, 2026-12-13,
   "The shadow over the car's front" below),
6. the shadow (ZERO/SRCALPHA, black, alpha 0x64, flat),
7. with the lock working, 20 quads: texture 202 (X8R8G8B8 256x256,
   additive by colour, black transparent), ONE/ONE, SHADEMODE FLAT,
   FOGENABLE off, ZENABLE on at z 0.0 with ZWRITEENABLE off, MODULATE
   with vertex colour ffff1200: the flare star, its hexagons and the
   tail-light glows. With the lock refused this pass had no draw tokens
   at all,
8. the HUD (A1R5G5B5 textures, SRCALPHA/INVSRCALPHA, rhw 100).

The fix (2026-11-12): a 16-bit Z buffer gets a linear R16 twin that Lock
returns (`hal32/design.md`). Measured on the way: a VRAM twin written by
the CPU through BAR1 held the race below 10 fps, the 2D engine writing
system memory ran at 60 MB/s (the race at 17 fps), M2MF did the copy in
1.1 ms and the CPU conversion of 1024x768 took 1.5 ms (the race at the
60 Hz vsync rate).

#### 1600x1200: the lock's cost (ours, reduced)

Conditions: Time Attack on NeoCity, the car standing on the start line,
lens flares on, vsync off, HAL Profile 1 (2026-11-13).

- **Seen**: smooth at 1024x768, stuttering at 1600x1200 (by eye).
- **What the game does with the lock**: one Lock of the Z buffer a
  frame, flags 0x441 (DDLOCK_WAIT, writable). It holds the lock 9-90 us
  without a rectangle (it reads a few depths) and changed the buffer in
  none of about 2000 writable locks (a checksum). The first four locks
  of a race are DDLOCK_WRITEONLY and write the whole buffer (15 of 15
  bands copied back, once).
- **Before**: 68.5 fps (flips 68.1 a second), 14.5 ms a frame, 13.6 ms
  of it in the HAL. The lock took 10.4 ms (the wait for the frame's draws
  and the M2MF copy of the 7.5 MB depth 6.8 ms, the CPU conversion 3.6
  ms), then before the next draw 1.8 ms of conversion and a 7.5 MB copy
  back. Separately timed: draws 2.9 ms, copy 3.8 ms (2.0 GB/s into
  system memory), conversion 3.6 ms. 1024x768: 162 fps, the lock 3.15
  ms. With the lock refused: 280 fps at 1600x1200, 3.55 ms a frame, 2.75
  ms in the HAL (and no lights).
- **After banding and copying back only what changed**: 127 fps (flips
  126-127 a second), 7.9 ms a frame, 6.9 ms in the HAL. The lock took
  4.96 ms (the first band 1.8-2.2 ms after the call, the rest of the copy
  at 2.7 GB/s), the comparison 0.7-0.8 ms, "0 of 15 bands changed".
  1024x768: 256 fps (flips 252), the lock 1.6 ms, the comparison 0.2 ms.
- **After the card converts the depth to 16 bits inside the lock** (the
  same race, the card path then the CPU path then the card again):
  1600x1200 card 142.0-142.5 fps (7.03 ms a frame, 6.07 ms in the HAL),
  the lock 4.06-4.08 ms (3.2 ms of it waiting: the frame's draws about 2
  ms, then the pass and the copy), shadow CPU 1.41 ms. CPU path
  126.5-127.0 fps, the lock 4.83 ms, shadow CPU 1.99 ms. Card again
  142-143 fps. 1024x768: card 273.5-277 fps, the lock 1.18-1.30 ms, CPU
  path 250.8-251.0 fps, the lock 1.65 ms. The final build in a later
  boot: 137.5-138.5 fps at 1600x1200, the lock 3.93-3.96 ms (host load
  moves these, the A/B pairs are the comparison). The lights are as with
  the CPU path (49 isolated pixels differ by more than 24 between the two
  captures: capture noise at edges).
- **What the stutter was**: with vsync off, 68 fps on the 60 Hz screen
  means one frame in eight never shown (75 of 600, "latest wins"), a
  hitch about every eighth refresh. Probably that, or places where the
  frame took longer (not measured). With vsync on, 1600x1200 holds 60.0
  fps with every flip shown. The old build also held 60 at the start line
  and in 12 s of driving (2 s windows of 59.4-60.5).
- Also measured: the 2D engine detiles the depth into pitch-linear VRAM
  in 1.1 ms (7 GB/s), but M2MF from there into system memory is no
  faster (2.6 ms for the rest, 110 fps).

What remains of the lock's cost is the wait for the frame's draws, the
pass and the copy, which PGRAPH runs one after the other, and the
write-back's comparison (0.7 ms of CPU a frame for a game that writes
nothing). [open-points.md](open-points.md) tracks it.

#### The shadow over the car's front (ours, fixed)

Seen on the test PC with the 8800 GT (2026-12-13): in the start
sequence of a quick race on RedRock the front half of the player's car
looks translucent and dark, with its shadow on it. Reproduced there with
the driver of 2026-12-12 and the PC's `MotorHead.CFG` (1024x768,
TrueColour, CarShading Reflection, Shadow and Halos On, LensFlares Off):
in the capture frames of the camera that looks at the car from ahead,
the bumper and hood are a grey box and the headlights are dark.

A per-draw trace of three frames (a temporary trace build on the same
PC, 2026-12-13) shows why:

- The car (textures 200 and 14) is opaque: ALPHABLENDENABLE off,
  ZWRITEENABLE on, ZFUNC LESSEQUAL, ZBIAS 0, MODULATE with textures in
  the display's format, which has no alpha.
- After it the state group of item 5 above sets ZBIAS 16 and leaves it
  set. The headlight and tail-light glows (texture 202, ONE/ONE), the
  shadow and the HUD follow with ZBIAS 16, ZWRITEENABLE off and ZFUNC
  LESSEQUAL. The next frame's sky still has it, and ZBIAS is 0 again
  before the track.
- The shadow is 3 by 3 black quads on the ground, ZERO/SRCALPHA, vertex
  alpha 0x64 inside and 0xdc at the rim.

The HAL's ZBIAS was a polygon offset toward the viewer with a slope
factor -n beside its units of -n steps of the Z format (Wine's legacy
depth bias). The ground seen at a grazing angle has a steep depth
slope, so the factor's term is the larger one. In the chase view the
shadow's middle quad goes from z 0.843 to 0.919 over 147 rows, about
5.1e-4 a row: factor 16 moves it about 8.2e-3 toward the viewer, 34
times the 16 D16 steps (2.4e-4) of the units, while the whole car spans
z 0.806 to 0.921. In the frame from ahead, where the car is about 50
pixels wide, the middle quad goes from z 0.98775 to 0.98835 over 3 rows.
There the offset (about 3e-3) is several times the depth range of the
whole car (0.98757 to 0.98840), so the shadow lies over every part of
the car its quads cover on the screen: the bumper and the hood, darkened
to between 0.39 and 0.86 of their colour, and the headlights' glows with
them.

With the factor 0 and the units as they are (a temporary build, the same
PC and race, 2026-12-13) the car's front is whole, the headlights are
bright, and the shadow still lies on the road around the car in the
chase view. d3dtest, `d3dtest legacy` and d3d8test (its ZBIAS scene
with the decal on the tilted plane included) pass with that build, 0
failures.

The fix: in a pre-DX7 context ZBIAS is n steps of the Z format and
nothing else, while DX7 and DX8 contexts keep the slope factor
(`hal32/design.md` section 14 has the reasons, `d3d/zbias.h` the
values). d3dtest draws the case: a shadow with ZBIAS 16 on a steep
ground under a nearer object, through the DX6 and DX5 interfaces. With
it the start sequence's view from ahead shows the car's front whole and
the headlights bright, and the chase view the shadow on the road under
the car (the test PC, the 8800 GT, capture frames, 2026-12-13, with
factor 0 on every interface and again with the factor on DX7 and DX8
contexts only, LensFlares On the second time). On that PC the game's
CD is an image mounted through Daemon Tools as D:, and without it the
game says "Please insert Motorhead CD". rcinput.vxd's Left moves "Exit
to windows" to "Yes, please", and the game leaves `MotorHead.CFG` byte
for byte as it was.

### The Neverhood

**State: its intro runs on the test PC** (640x480x8, 2026-12-05).
DreamWorks, 1996, from the games disk. A DirectDraw game. `nhc.exe` looks
for `*.BLB` in its own folder, then in `<Data Drive>\Data`
(`HKLM\SOFTWARE\DreamWorks Interactive\Neverhood`, read from the
executable's code), and says "Error reading CD-ROM" without them. With
the CD's `DATA\*.BLB` copied beside it the game runs without the CD.

### Quake 2

**State: 3.14 (the retail CD) runs in the reference VM, gates 8.1 and
8.2 passed (judged by eye, 2026-11-17), and the 3.20 executable with the
3.14 renderer runs on the test PC (2026-11-18). At GL 1.4.0 it draws its
particles as attenuated round points** (the reference VM, card B,
2026-11-27). OpenGL is its renderer `ref_gl.dll` (or `ref_soft.dll`),
from the retail CD's `Install/Data`, unpatched.

**"VirtualAlloc commit failed"** at its start means Windows' virtual
memory is switched off. Windows 98 counts every committed allocation
against RAM plus the swap file, so Quake 2's memory at 1024x768 finds no
room without a swap file, even with RAM free. With the swap file on it
starts (the test PC, the 8800 GT, 2026-12-13).

#### What it asks for

Read with `glstrings.py --aggregate [--archives]` (2026-11-15). The CD
image's data track was converted from its raw 2352-byte sectors to an
ISO (the filesystem's 189909 sectors lie inside track 1's 190284 mode-1
sectors), its `Install/Data` copied to `$GAMES_SRC/Quake 2`.

- It binds GL by name (`gl_driver` "opengl32", the cvar in both
  `quake2.exe` and `ref_gl.dll`). Extensions looked for, all optional
  with a "not found" message: `GL_SGIS_multitexture` (the old SGIS name,
  not ARB), `GL_EXT_point_parameters`, `GL_EXT_paletted_texture` with
  `GL_EXT_shared_texture_palette`, `WGL_EXT_swap_control`,
  `WGL_EXT_gamma_control`, and the NVIDIA gamma pair
  (`wglSet/GetDeviceGammaRampNVIDIA`).
- Settings: `gl_ext_multitexture`, `gl_ext_pointparameters`,
  `gl_ext_palettedtexture`, `gl_ext_swapinterval`, `gl_ext_gamma_control`,
  `gl_allow_software`, `gl_bitdepth` ("requires Win95 OSR2.x").
- `3dfxgl.dll` and `pvrgl.dll` beside it are 3dfx's and PowerVR's MiniGL
  drivers, used only when `gl_driver` names them.
- Timedemos in `baseq2/pak0.pak`: `demo1`, `demo2` (gate 8.1).

#### In the reference VM

Copied to `C:\Q2` without the videos, the CD image in the drive: the
retail executable, which reports itself as 3.14, refuses to start
without it ("You must have the Quake2 CD in the drive to play"). It
finds `WGL_EXT_swap_control` and none of the others, and calls no entry
the driver does not have (no stub line in the log). With the array
extensions reported (`GL_ARB_multitexture`, `GL_EXT_texture_env_add`,
`GL_EXT_compiled_vertex_array`, `GL_EXT_bgra`,
`GL_EXT_draw_range_elements` beside `WGL_EXT_swap_control`) it prints
the longer `GL_EXTENSIONS` and still enables only `WGL_EXT_swap_control`:
3.14 asks for multitexture only by the SGIS name and for no locked
arrays.

- **Frame rates on the build of 2026-11-16** (`timedemo 1`, `map
  demo1.dm2`, 689 frames, card B, the driver's vsync setting off): in a
  window 640x480 276.8 and 281.0 fps, 1024x768 215.7. Full screen
  640x480 277.7, 800x600 254.3, 1024x768 150.9 in one run and 214.4 and
  214.9 in two later ones, 1600x1200 143.7, 640x480 with `gl_bitdepth
  16` 283.9. The demo is 2.4 to 4.8 s long, so the load at its start is
  in the figure. With the setting "application": `gl_swapinterval 1`
  60.1 fps, `0` 281.8. No stub line, no `FAULT`, no `[E]`, no frame
  dropped. The figures since the read-back after each vertex copy went:
  [OpenGL against Direct3D](#opengl-against-direct3d-where-the-time-goes)
  (371 fps) and "At GL 1.4.0" below.
- **Modes and switching**: its mode list is its own (`gl_mode` 3, 4, 6,
  9 are modes the display offers, 5, 7 and 8 are not). `vid_fullscreen
  0`/`1` typed ten times each: 22 mode sets, the timedemo unchanged
  after. Alt+Tab minimises its window and leaves the display's mode as
  it is. A full-screen MS-DOS Prompt beside its window: it goes on
  drawing, the frames are dropped, the picture is back with the desktop.
- **The picture** (console, world with lightmaps, models, the status
  bar) is right in the screenshots and by eye (gates 8.1 and 8.2,
  2026-11-17).
- **16 bpp**: on a 16-bpp desktop (`NVSET mode 1024x768x16`) in a 640x480
  window (`+set vid_fullscreen 0 +set gl_mode 3 +map demo1.dm2`): "GL
  PFD: color(16-bits) Z(24-bit)", format 1 (R5G6B5, depth 24, stencil
  8), the picture right.
- **Its window dragged** by the title bar (`in_mouse 0` in its console
  first, else it holds the pointer) follows the pointer with the game
  drawing all the way (the guest's full-window drag), draws on at the
  new place and leaves the desktop repainted behind it, no `[E]` or
  `FAULT` line (captures before, during and after, the reference VM,
  card B, 2026-12-03).
- `logfile 2` writes `baseq2/qconsole.log`, which is how the frame rates
  are read.

#### Water polygons too bright (ours, fixed)

Seen by eye in the gate runs of 2026-11-16, right by eye on 2026-11-17.
Quake 2 draws everything under `glShadeModel(GL_FLAT)`
(GL_SetDefaultState) and its translucent water as triangle fans of
subdivided 64-unit polygons with `GL_MODULATE` and one `glColor4f(i, i,
i, 0.33 or 0.66)` (R_DrawAlphaSurfaces, EmitWaterPolys). The world's
other polygons use `GL_REPLACE` and read no colour, the models
`GL_SMOOTH`. Flat shading went through the 3D class's SHADE_MODEL FLAT,
which holds a colour at the provoking vertex's c / w, and the pixel
program's perspective read made c w_pixel / w_vertex of it
(docs/hw/3d.md): a fan whose last vertices lie farther than the pixel
came out darker and more transparent, one whose provoking vertex is
nearer brighter, up to white and opaque, by fan and by triangle,
changing with the view. Not the window, the size or the map: any water
near the viewer shows it (`map mine1`, the spawn: the slime at the
bottom of the picture in two bright wedges). With the pixel programs'
colours as flat inputs (`ffps_key.flat`) the same view is even. The
seams along the blocks' edges in the report are not judged separately:
the per-vertex warp of the texture coordinates is Quake 2's own, the
brightness steps between the fans were this defect. `demo1.dm2` (base2,
about 60 s) passes no water. Quake 2 wants its CD in the drive (the CD
image, an Explorer window opens at the change).

#### At GL 1.4.0

It runs at every GL level as at GL 1.1, with the same "...using" and
"not found" lines and no stub or new GL error (the reference VM, card B,
2026-11-22 to 2026-11-27, the runs per level:
[history/opengl-runs-2026-11.md](history/opengl-runs-2026-11.md)). It
asks for nothing of S3TC. At 1.4.0 (2026-11-27) it prints "...using
GL_EXT_point_parameters" and takes `glPointParameterfEXT` and
`glPointParameterfvEXT`: **the particles (blood in the frames taken) are
round, smoothed points whose size falls with distance, and with
`gl_ext_pointparameters 0` textured triangles.** `+set timedemo 1 +map
demo1.dm2` at 1024x768 with `+set gl_swapinterval 0` (the installed
configuration has 1: 59.9 fps): 378.8, 380.0 and 379.0 fps with the
points, 377.5, 378.2 and 377.3 without (frames every 0.6 s of
`demo1.dm2` at normal speed for the pictures, the CD in the drive).

On the test PC: [The bare-metal runs](#the-bare-metal-runs-on-the-test-pc).

### Quake III Arena (1.11 and 1.32)

**State: 1.11 and 1.32 run in the reference VM, gate 8.3's timedemos
complete, judged right by eye (gate 8.3, 2026-11-16), 1.32 also on the
test PC (2026-11-18). 1.11 compresses its textures through `GL_S3_s3tc`
by default. At GL 1.4.0 both print the extension string whole** (the
reference VM, card B, 2026-11-27). The retail CD's `Quake3/` folder,
"Q3 1.11" (`quake3.exe`, the renderer linked in, linked 1999-11-24),
unpatched. The CD also carries the point releases 1.16n to 1.32 in
`Patches/`.

#### What it asks for

- **1.11** (`quake3.exe`, copied with `Quake3/baseq3` off the ISO to
  `$GAMES_SRC/Quake III Arena`, read with `glstrings.py` 2026-11-15):
  extensions looked for, each optional: `GL_ARB_multitexture`,
  `GL_EXT_compiled_vertex_array`, `GL_EXT_texture_env_add`, `GL_S3_s3tc`
  (1.11 does, Wolfenstein 1.0 does not), `WGL_EXT_swap_control`,
  `WGL_3DFX_gamma_control`. Timedemos in `pak0.pk3`: `demo001`,
  `demo002`. Gate 8.3's `demo four` needs the 1.32 point release (on the
  CD, an installer for Windows).
- **1.32** (`quake3.exe` of the point release, linked 2002-10-07, "Q3
  1.32", SHA-256 1ddf68b5...829cc0, read with `glstrings.py`
  2026-11-16): binds all 336 GL 1.1 entries and the five extension
  entries `glActiveTextureARB`, `glClientActiveTextureARB`,
  `glMultiTexCoord2fARB`, `glLockArraysEXT`, `glUnlockArraysEXT`.
  Extensions looked for as 1.11's (`GL_ARB_multitexture`,
  `GL_EXT_compiled_vertex_array`, `GL_EXT_texture_env_add`,
  `GL_S3_s3tc`, `WGL_EXT_swap_control`, `WGL_3DFX_gamma_control`),
  modules `opengl32` and `3dfxvgl`. Its paks add the demos `demo000`,
  `demo001` (protocol 48, pak4), `demo127` (pak5) and `four` (pak6 as
  `four.dm_66`, pak8 as `four.dm_68`, the same bytes. 1.32 plays the
  first it finds of 66, 67, 68).

#### Quake III Arena 1.11 and 1.32 in the VM

Card B through nv50gl.dll in the VM, 2026-11-16, native path, full
screen 1024x768 at 32 bpp (`r_mode 6`, the desktop's depth, `r_colorbits`
0), the driver's vsync setting off and no frame limit, sound on (SB16,
DirectSound), pixel format 1 (Quake III's `GLW_ChoosePFD( 32, 24, 8 )`
scan picks it among 26), `GL_EXTENSIONS` with the six array and swap
extensions.

**How it is run.** The retail 1.11 is on the games disk as `E:\Quake III
Arena` (copied from the CD, not installed: no registry key, no `q3key`).
1.11 carries a CD check ("Game CD not in drive") and runs with the CD
image in the drive (`hmp change ide1-cd1`, which starts the CD's autorun
menu, `F:\DEMO32.EXE`, closed with rcagent). 1.32 starts without the CD.
Both run from rcagent with `+set logfile 2 +set r_mode 6 [the variant]
+set timedemo 1 +set nextdemo quit +demo NAME`: the demo plays, the fps
line goes to `baseq3\qconsole.log`, `nextdemo quit` ends the game.
**Quake III archives every setting it is given in `q3config.cfg` at
exit** (`r_ext_multitexture`, `r_primitives`, `cg_shadows`, `r_flares`,
...): a first series of variant runs accumulated them, and every run
since starts from the CD's 38-byte `q3config.cfg` put back first.
Pictures are rcagent's GDI screenshots of the desktop (the swap copies
into GDI's screen), views with `+devmap MAP`, the console (`` ` ``) and
`/setviewpos X Y Z YAW` (without the slash Quake III says it as chat,
and the teleport slides the player a little further). The scripts, logs
and pictures are not in the repository.

**The point release.** `Patches\q3pointrelease_132.exe` from the CD (a
MindVision Installer VISE setup, 29 MB) run in the guest: Welcome,
destination (default `C:\Program Files\Quake III Arena`, 30496 KB),
Ready, the PunkBuster page, "Install PunkBuster?" answered No, Finished.
It neither asked for nor looked for the retail files. It wrote
`quake3.exe`, `Readme132.txt`, `baseq3\pak1.pk3` to `pak8.pk3` (26 MB),
`Extras\cs` and an uninstall log there. Installed on C: rather than on
the games disk because writes to E: stall the guest (docs/environment.md
5.2, "Adding a large file"). The files were copied out with rcagent and
onto the games disk with mtools with the VM off (`quake3.exe` and
`pak1.pk3` replaced, `pak2`-`pak8` and `Readme132.txt` added), so
`E:\Quake III Arena` is 1.32 (1.11's `quake3.exe` and `pak1.pk3`
replaced). The host's `$GAMES_SRC/Quake III Arena` is the retail 1.11.
The installer's own copy stays on C: (27 MB, no `pak0.pk3`, its Start
menu entry does not start a game).

**Frame rates** (`timedemo 1`, the setting given on the command line
over the CD's configuration, 1.11 `demo001`, 1346 frames on q3dm7 with
the CD in the drive, 1.32 `demo four`, 1260 frames, without it):

| Setting | 1.11 `demo001` | 1.32 `demo four` |
| --- | --- | --- |
| defaults (`rendering primitives: single glDrawElements`, multitexture and CVA on, `r_flares` 0, `cg_shadows` 1) | 237.2, 235.7, 236.3, 236.8 | 232.6, 233.9, 234.9, 234.5 |
| `r_ext_multitexture 0` | 206.6 | 208.6 |
| `r_ext_compiled_vertex_array 0` (strips through `glArrayElement`) | 138.5 | 131.7 |
| `r_primitives 1` (strips through `glArrayElement`) | 138.5 | 132.8 |
| `r_primitives 3` (immediate mode) | 143.6 drawn wrongly, 141.7 after the fix below | 138.1 |
| `cg_shadows 2` (stencil shadow volumes) | 113.5 | 115.4 |
| `r_flares 1` | 236.2 | 232.7 |

Every run completed: no stub called (no "not implemented" line), no
`FAULT`, no `[E]` line, no frame dropped (the ICD's swap statistics:
1379 and 1294 swaps copied). The host ran a capture viewer (about 45 %
of a core) throughout, not a quiet host by the rule above, and runs back
to back agree within 1 %. The strip variants
(`r_ext_compiled_vertex_array 0`, `r_primitives 1` and `3`) send each
strip with its own `glBegin`/`glEnd` (`tr_shade.c`
R_DrawStripElements). Where their time goes is not profiled. The later
figures (at GL 1.4.0 and since the read-back after each vertex copy
went) are below and in
[OpenGL against Direct3D](#opengl-against-direct3d-where-the-time-goes).

**What Quake III calls that was not there.** Nothing in any of these
runs: the stub census (the ICD logs a stub's name once) is empty for
both versions, the menus, the intro cinematic and `devmap`. The two
calls the ICD was given for it, from the source: **`glCallList`** is
reached only by a surface type no shipped map has (`tr_surface.c`
RB_SurfaceDisplayList), not seen. **`glReadPixels(GL_DEPTH_COMPONENT)`**
for the flares is never made: in 1.32 `r_flares 1` with `r_speeds 6`
counts "flare adds:0 tests:0 renders:0" in every frame on q3dm7 (id's
1.32 source has `RB_SurfaceFlare`'s body under `#if 0` and the call of
`RB_AddDlightFlares` commented out), and 1.11 under `r_flares 1` made no
read on an earlier build whose depth read was a logging stub.
**`glReadPixels(GL_STENCIL_INDEX)`** is made by the developer setting
`r_measureOverdraw 1` (typed in the console under `devmap`, since given
on the command line it is reset as a cheat): the whole 1024x768 stencil
buffer a frame, Quake III's overdraw "dc" 2.18 to 3.22 on q3dm0, at
about 2 frames a second while the read went through the staging buffer
in VRAM by BAR1, uncached. The ICD reads back through system memory
(`gl/design.md` sections 3 and 11). The game is not measured with it.

**What looked wrong, and the fix.** `r_primitives 3` drew the
multitextured world dark or with the wrong texels (q3dm0: floors black,
walls untextured, screenshots not in the repository). **Quake III's
bug, met by gl/'s strictness**: its immediate path
(`code/renderer/tr_shade.c` R_ArrayElementDiscrete, "just for OpenGL
conformance testing") calls `glMultiTexCoord2fARB(0, ...)` and `(1,
...)` with the unit's number instead of `GL_TEXTURE0_ARB`/
`GL_TEXTURE1_ARB`. gl/ answered GL_INVALID_ENUM and both units kept
stale coordinates. Mesa takes any target's low three bits without an
error (`vbo_attrib_tmp.h`). gl/ takes 0 and 1 as the units since
2026-11-16 (logged once: "glMultiTexCoordARB with target 0: taken as
GL_TEXTURE0_ARB (Quake III's r_primitives 3)"), and the scene
`compat/unit-numbers` holds it (card B and the VM). The pictures of
`r_primitives 3` are the defaults'.

**Pictures** (screenshots, not in the repository): `demo001` at normal
speed (lightmaps, models, the HUD, the lagometer, whose top half is its
red background `gfx/2d/lag.jpg`). q3dm0 (1.11 and 1.32): **the mirror**
(`textures/common/mirror2` at y = -1341) shows the player model and the
room reversed, the "QUAKE III" sign above it mirrored. **The portal**
(`textures/sfx/portal_sfx`, its camera at 188 -376 72) shows the
distant room inside its ring up close and fades to grey from further
away, as its shader asks. The same views with `r_ext_multitexture 0`,
`r_ext_compiled_vertex_array 0`, `cg_shadows 2` (the model's shadow
volume on the floor instead of the blob, also in the mirror) and, after
the fix, `r_primitives 3` match the defaults' (the differences are the
player's position after the teleport's slide and the animations). The
intro cinematic and the CD key screen (1.32 asks for the key at start:
the copy has no `q3key`, while demos and `devmap` from the command line
do not need it) draw right.

#### At GL 1.4.0

Both versions run at every GL level as at GL 1.1, with the same lines
and no stub or new GL error (the reference VM, card B, 2026-11-22 to
2026-11-27, the runs per level:
[history/opengl-runs-2026-11.md](history/opengl-runs-2026-11.md)). They
take no 1.4 name. At 1.4.0 (2026-11-27) 1.32's `demo four` timedemo at
1024x768x32 ran at 320.3 and 319.9 fps, and 1.11's `demo001` from
`C:\Q3A111` with its CD at 314.2 and 317.5. Both print the string whole
(1030 characters with "GL_EXTENSIONS: " on the 1015-byte build). With
S3TC, with the multisample pixel formats, under forced FSAA and with
transparency antialiasing: [S3TC](#s3tc-in-the-opengl-programs),
[multisample formats](#multisample-pixel-formats-in-the-opengl-programs),
[forced FSAA](#forced-fsaa-in-the-opengl-games),
[transparency antialiasing](#transparency-antialiasing). On the test PC:
[The bare-metal runs](#the-bare-metal-runs-on-the-test-pc).

### Return to Castle Wolfenstein 1.0

**State: the single player plays its intro and levels, the multiplayer
loads a map, gate 8.4 passed** (judged by eye, the reference VM,
2026-11-17), **and the single player ran 30 minutes of saved games on
the test PC** (2026-11-18). The multiplayer `checkpoint` timedemo is not
available: it comes with the multiplayer patch, which is not on the
disc, and the gate does not ask for it. The retail CD, unpatched:
`WolfSP.exe` ("Wolf 1.0.0", single player) and `WolfMP.exe` ("Wolf 1.0",
multiplayer), the renderer linked in, linked 2001-11-13.

#### What it asks for

Read from the files on the host (2026-11-15) and in the 1.41 source.

- **Driver**: `r_glDriver` "opengl32" (the installed `Main/wolfconfig.cfg`).
  Before loading it the game tries `Glide3X` and `Glide2X`. If one loads,
  it loads `gl/openglv5.dll`, then `gl/openglv3.dll`, and makes that the
  driver unless `r_glIgnoreWicked3D` is 1 (the strings. The 1.41 source,
  `src/win32/win_glimp.c:1251-1268`, does the same). Those two files are
  Metabyte's OpenGL drivers for 3dfx Voodoo5 and Voodoo3 (Wicked3D's
  WickedGL, version resource "OpenGL Client DLL" 4.99, 345 `gl*` exports,
  no ICD entries, importing glide2x/glide3x). With no Glide DLL installed
  (the VM, the test PC) the game takes `opengl32`. A Glide wrapper
  installed later would take it away from the ICD. If opengl32 fails it
  tries `3dfxvgl`.
- **Pixel format**: GDI's `DescribePixelFormat`, `SetPixelFormat` and
  `SwapBuffers` are imported from gdi32, `ChoosePixelFormat` is not (the
  engine scores the formats itself). The `wgl*PixelFormat` names are for
  minidrivers. The installed config asks `r_colorbits` 32, `r_depthbits`
  24, `r_stencilbits` 8 (`r_texturebits` 32).
- **Entry points named**: all 336 of GL 1.1 and the 21 `wgl*` exports of
  OPENGL32.DLL (the qgl table), `glActiveTextureARB`,
  `glClientActiveTextureARB`, `glMultiTexCoord2fARB`, `glLockArraysEXT`,
  `glUnlockArraysEXT`, `wglSwapIntervalEXT`, `wglGetDeviceGammaRamp3DFX`,
  `wglSetDeviceGammaRamp3DFX`, and in the single player also
  `glPNTrianglesiATI` and `glPNTrianglesfATI`. Of these the ICD lacks
  only PN triangles and 3dfx gamma, which it does not offer.
- **Extensions**, both executables: `GL_ARB_multitexture`,
  `GL_EXT_compiled_vertex_array`, `GL_EXT_texture_env_add` (also as the
  bare substring `EXT_texture_env_add`),
  `GL_EXT_texture_compression_s3tc`, `WGL_EXT_swap_control`,
  `WGL_3DFX_gamma_control`. The single player only:
  `GL_ATI_pn_triangles`, `GL_EXT_texture_filter_anisotropic`,
  `GL_NV_fog_distance`. **Not** `GL_S3_s3tc`, which the 1.41 source
  checks after the EXT name. The multiplayer 1.0 does not look for
  `GL_NV_fog_distance` either (the 1.41 multiplayer source does).
- **What the 1.41 single-player source does with them** (2026-11-16, the
  1.0 single player does the same in the VM):
  `GL_EXT_texture_filter_anisotropic` is found and ignored whatever
  `r_ext_texture_filter_anisotropic` says ("always ignored.
  unsupported.", `src/win32/win_glimp.c:1054-1073`, the only call is
  `glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT)` behind a flag it never
  sets, `tr_init.c:812-820`). `GL_NV_fog_distance` with
  `r_ext_NV_fog_dist` 1 makes `R_Fog` set `GL_FOG_DISTANCE_MODE_NV` to
  `r_nv_fogdist_mode` (default `GL_EYE_RADIAL_NV`, `GL_EYE_PLANE` and
  `GL_EYE_PLANE_ABSOLUTE_NV` are taken by name, `tr_cmds.c:456-467`).
  `R_Fog` (`tr_main.c:67-153`, with `r_wolffog`) sets the mode (default
  `GL_LINEAR`), colour, density, `glHint(GL_FOG_HINT, ...)` from the
  map's fog (default `GL_DONT_CARE`), start and end (`r_zfar` overrides
  the end), then clears to the fog colour.
- **Hardware table**, the lower-cased renderer string compared with:
  "geforce", "quadro", "radeon" (the 1.41 source sets
  `r_highQualityVideo` 1 for these), "matrox" (extensions off), "rage
  128", "rage pro", "s3 savage4", "permedia2", "riva 128", "riva tnt",
  "banshee", "voodoo3", "voodoo graphics/1 tmu/2 mb", "glzicd". The
  ICD's renderer strings, "W98NV50 GeForce GTS 250 (NV92)" and on the
  8800 GT "W98NV50 GeForce 8800 GT (NV92)" (`gl/caps.c`), hold
  "geforce" and none of the others.
- **The installed `wolfconfig.cfg`** (written by an earlier run on some
  other driver): `r_ext_compressed_textures` 0 (the 1.41 source's
  default is 1), `r_ext_NV_fog_dist` 0 (the game writes 0 when the
  extension is missing, `win_glimp.c:1084-1088`),
  `r_ext_texture_filter_anisotropic` 0, `r_ext_ATI_pntriangles` 0,
  `r_ext_multitexture` 1, `r_ext_compiled_vertex_array` 1,
  `r_ext_texture_env_add` 1, `r_ext_gamma_control` 1, `r_ignorehwgamma`
  1 (no gamma ramp), `r_swapInterval` 0, `r_primitives` 0. There is no
  `wolfconfig_mp.cfg`: the multiplayer game never ran.
- **Demos**: none. No `demos/` member in any of the six pk3 files and no
  loose demo. Gate 8.4's `checkpoint` is the multiplayer patch's (the
  patch changes the executables, whose strings would then be read
  again). The single player's only reading is `cg_drawFPS`.

#### Return to Castle Wolfenstein 1.0 in the VM

Card B through nv50gl.dll in the VM, 2026-11-16, native path, full
screen 1024x768 at 32 bpp (the installed `r_mode 6`, `r_colorbits 32`),
the driver's vsync setting off and no frame limit, sound on (SB16),
`GL_EXTENSIONS` with `GL_NV_fog_distance` and
`GL_EXT_texture_filter_anisotropic` beside the six array and swap
extensions.

**How it is run.** `E:\Return to Castle Wolfenstein` as copied from the
games directory (not installed), its CD image in the drive (the CD's
autorun menu `F:\BIN\DEMO32.EXE` ignores WM_CLOSE, its EXIT button
closes it). Started from rcagent with `+set logfile 2` and the variant's
`+set` pairs. The single player 1.0 writes its console to
`Main\wconsole.log` (the 1.41 source's name, `rtcwconsole.log`, is the
multiplayer 1.0's). **The game archives every setting in
`wolfconfig.cfg` at exit** (as Quake III): every run starts from the
installed file put back first. It also writes on E: an autosave at every
level start (`save\autosave\MAP.svg`, replacing the installed
`cutscene1`, `escape1`, `village1`), `save\current.svg` and
`hunkusage.dat`. The multiplayer creates `wolfconfig_mp.cfg` and
rewrites `rtcwkey` (169 bytes to 166): all put back from the host's copy
after the runs. Driving it: the console key (QEMU's `grave_accent`)
works in menus and cinematics. In a game a command needs its slash (the
text is said as chat otherwise: `quit` came out as "WolfPlayer: quit").
The menu's PLAY and a difficulty run `spmap cutscene1` (`ui/play.menu`),
typed in the console the same. The briefing pages (`ui/pregame.menu`)
wait for their forward arrow in the bottom right corner, clicked with
QEMU's PS/2 mouse (`mouse_set 2`, the pointer pushed into the corner,
30 x 25 mickeys back, a click. In the very corner the click misses the
item). The scripts, logs and pictures are not in the repository.

**What it picks** (its console log, and the ICD's log agrees): "26 PFDs
found", "PIXELFORMAT 1 selected" (32-bit colour, depth 24, stencil 8).
"...using" `GL_EXT_texture_env_add`, `WGL_EXT_swap_control`,
`GL_ARB_multitexture`, `GL_EXT_compiled_vertex_array`. "not found"
`GL_EXT_texture_compression_s3tc`, `WGL_3DFX_gamma_control`,
`GL_ATI_pn_triangles`. "...ignoring" `GL_EXT_texture_filter_anisotropic`
and `GL_NV_fog_distance` (the installed config has both cvars at 0).
"rendering primitives: single glDrawElements", "texturemode:
GL_LINEAR_MIPMAP_NEAREST", "compressed textures: disabled", "NV distance
fog: disabled". With `+set r_ext_NV_fog_dist 1 +set
r_ext_texture_filter_anisotropic 1`: "...using GL_NV_fog_distance", "Fog
Mode: GL_EYE_RADIAL_NV", "NV distance fog: enabled". The anisotropy
extension is "...ignoring" still: the 1.0 binary does what the 1.41
source says ("always ignored. unsupported."), so only the driver tab's
forced level reaches its textures. The multiplayer 1.0 from its own
defaults (no `wolfconfig_mp.cfg`): 640x480, "PIXELFORMAT 2 selected"
(depth 24, no stencil), the same four extensions used. The ICD: one
pixel format set, one context, `wglGetProcAddress` of
`wglSwapIntervalEXT` and the three multitexture entries among its calls.

**Runs** (single player unless said):

| Run | What | Swaps copied (none dropped) |
| --- | --- | --- |
| 1, before the fix below | the intro `wolfintro.RoQ` (letterboxed, about 90 s) to its end, the main menu, `spmap cutscene1`: the OSA briefing page, the in-engine cutscene in the OSA office, escape1's briefing, escape1's in-engine opening (the cell, the guard), then play: walked to the guard and took his Luger (the HUD's ammunition 8 / 4) | 81559 |
| 2, the fix in | the intro (its bars black), skipped with Esc. `spmap village1`: the briefing, the opening over the snowy, foggy village, the first room | 16192 |
| 3, `r_ext_NV_fog_dist 1`, `r_ext_texture_filter_anisotropic 1` | as 2: village1's opening with radial fog, a little thicker toward the picture's edges than run 2's depth fog at the same moments (`sp2-sp3-sheet.png`) | 12119 |
| 4, `com_maxfps 0`, `cg_drawFPS 1` | escape1's first playable view (the cell's door): **153, 160, 153, 142, 148 fps** read off five screenshots (each GDI screenshot costs the game a moment, and the host ran a capture viewer, about 45 % of a core) | 66061 |
| 5, `WolfMP.exe` | the menu, `devmap mp_beach`: the limbo menu, the beach as spectator | 7652 |

No run called a stub (no "not implemented" line), none logged `FAULT`,
a fence timeout or an `[E]` line. Nothing logged a `glHint` mode gl/
does not follow (the maps' fog hint is `GL_DONT_CARE`).

**What looked wrong, and the fix.** The intro's letterbox bars, above
and below the picture, showed noise in run 1 while the menus, the
briefing pages, the cutscenes' own bars and the levels were right. The
game draws the bars as two `DrawStretchPic`s with the script shader
`white` (`scripts/gfx.shader`: depth test on, `GL_LEQUAL`), at window
depth 0 (`client/cl_cin.c` CIN_DrawCinematic), on a depth buffer nothing
has cleared yet: no world was drawn before the intro. GL leaves a new
buffer's contents undefined. With the integer depth buffers of the
game's time every stored depth lies in [0, 1] and the bars always pass.
gl/'s depth buffer is Z32_FLOAT, and stale VRAM holds negative depths
and NaNs: on card B a `GL_LEQUAL` quad at window depth 0 on a new
drawable failed on 5 of 3072 and 688 of 3551 pixels (`gl-gpu
basic/fresh` without the fix). Since 2026-11-16 gl/ clears a drawable's
new buffers once before their first use (colour 0, depth 1, stencil 0),
and the bars are black (every pixel 0).

#### Bodies, cages and the skeleton "untextured" in escape1 (ours, fixed)

Seen by eye in the gate runs of 2026-11-16, right by eye on 2026-11-17.
escape1.bsp has one fog volume (`textures/sfx/fog_crypt`, the only one in
the maps looked at: escape2, village1, forest have none). A model inside
it is drawn by RB_StageIteratorVertexLitTexture (tr_shade.c: every
single-stage `rgbGen lightingDiffuse` shader, which the character
shaders are): the colour, texture coordinate and position arrays
enabled, then `glLockArraysEXT`, the textured draw, and RB_FogPass,
which fills `tess.svars.colors` (the array just drawn from) with the
fog's colour, calls `glColorPointer` with the same address and draws the
fog texture blended over the model. gl/ kept the locked copy of an array
while its pointer, size, type and stride were what they were, so the fog
pass drew with the lighting's colours: the fog texture's alpha times the
lit colour, a flat pale skin over the texture where the fog is dense
(the bodies, the heads and caps higher in the volume less).
gl*Pointer and glEnable/DisableClientState drop a locked array's copy
since (gl/arrays.c: the extension leaves changed contents undefined, and
the engine relies on the pointer call, also in its dynamic light pass
once a light). Quake III's fogged models take the same path. In the VM
after the fix: the intro of escape1 with the doctor, the guards, the
cage and the first room textured, no stub, fault or `[E]` line.

#### At GL 1.4.0

The single player runs at every GL level as at GL 1.1, with the same
lines and no stub or new GL error (the reference VM, card B, 2026-11-22
to 2026-11-27, the runs per level:
[history/opengl-runs-2026-11.md](history/opengl-runs-2026-11.md)). At
1.4.0 (2026-11-27) Options, System, Driver info lists every name of the
string in three columns (44 lines, the last `GL_SGIX_shadow`, in the
UI's array of 64 lines), and escape1 loads in 3.42 s (`CL_InitCGame`,
the first load of the boot). With S3TC and the multisample formats:
[S3TC](#s3tc-in-the-opengl-programs),
[multisample formats](#multisample-pixel-formats-in-the-opengl-programs).
On the test PC: [The bare-metal runs](#the-bare-metal-runs-on-the-test-pc).

### Sega Bass Fishing

**State: the attract loop, the menu, the lure selection and the fishing
are right, the water judged right by eye** (the reference VM,
2026-11-17). Activision Value, 1999, installed at `E:\Sega Bass Fishing`,
no CD needed. `Config.exe` offers only the controller and the music
source, no renderer or resolution.

- **What it does** (a temporary per-call DP2 trace, 2026-11-13): an
  IDirect3DDevice3 application according to the trace notes, arriving
  with ContextCreate interface 3 (the interface numbering is open,
  runtime.md §5). 640x480x16, a two-buffer flip chain, a 16-bit Z buffer
  (never locked). Two kinds of DrawPrimitives2 calls, both from
  vertex-buffer surfaces:
  - FVF 0x1c4 (D3DTLVERTEX, rhw 0.01..0.5, z 0.975..0.995, flags 0xc)
    for the 2D layers: the menu is five 128x128 and one 512x512 textured
    quads and the text quads.
  - **FVF 0x112 (XYZ | NORMAL | TEX1, untransformed, flags
    0x8/0x9/0x1c)** for the 3D scenes, with SETTRANSFORM (type 1 WORLD
    and 3 PROJECTION in the DX6 numbering, the projection [f 0 0 0][0 g 0
    0][0 0 1 1][0 0 -1 0]: near 1, far at infinity), WINFO (1 .. 20021),
    17 SETLIGHT tokens a frame (lights 1-15 disabled, light 0 enabled:
    one directional) and SETMATERIAL. The runtime gives the T&L HAL
    untransformed vertices, so the hardware transforms and clips.
  - TRIANGLESTRIP almost everywhere (16-primitive strips, lists of 1-5
    triangles), nothing indexed. States: ZENABLE, ZFUNC LESSEQUAL,
    CULLMODE CCW/CW and NONE, CLIPPING on, FOGENABLE on with FOGTABLEMODE
    NONE, TEXTUREPERSPECTIVE on, stage 0 MODULATE(texture, diffuse) with
    point or bilinear filtering, and **SHADEMODE FLAT on most of the
    textured draws** (the menu's quads, the sky and water strips, the
    boat), Gouraud on the lit models.
  - Many vertices are behind the eye (w down to -9282 with w up to 8115
    in the same strip, strips with every vertex at w < 0). The hardware
    clips them all (no draw with rhw <= 0 or z outside [0, 1] on that
    path).
- **"Polygons all over the place" (ours, fixed 2026-11-13)**: reported
  as the main menu unusable, stray polygons, elements overdrawn,
  reproduced as a white menu with coloured wedges where its lake picture
  belongs and huge pink/lavender wedges for the lodge scene's sky. Every
  FLAT-shaded textured triangle came out in one texel's colour: the
  backend put the pixel program's colour inputs where the program first
  read them (the texture coordinate first with MODULATE(texture,
  diffuse)), and SHADE_MODEL FLAT flattened the interpolants at
  SEMANTIC_COLOR, the coordinate. Several lures on the screen at once
  are the lure-selection screen, correct. After the fix: the Activision
  and Sega logos, the lodge with clouds and its reflection, the boat, the
  underwater scene, the cape, the main menu over its lake picture with
  the 3D boat, Arcade mode's area select, the lure selection and the
  fishing at the lodge with the HUD (captures not in the repository).
- **The water brighter and darker by triangle (ours, fixed
  2026-11-17)**: "seams/triangles" on the lake (seen by eye, 2026-11-16),
  a band of it much brighter than the rest with a sharp diagonal edge (a
  screenshot, not in the repository). The water strips are lit and drawn
  with SHADEMODE FLAT. SHADE_MODEL FLAT holds a colour at the first
  vertex's c / w, and the pixel program's perspective read made c
  w_pixel / w_vertex of it (docs/hw/3d.md): each triangle brighter or
  darker by how far its first vertex lies from the pixel, strongest near
  the camera. The cause is as old as flat shading in the HAL (the fix of
  2026-11-13 moved the flattening from the texture coordinates to the
  colours, where this error took its place), so the water of 2026-11-13
  had it too. The HAL's pixel programs
  take flat colour inputs since (`ffps_key.flat`, `ps_flat` behind a
  pixel shader). d3dtest "flat shading, a different rhw at each vertex"
  and the IDirect3DDevice3/2 scene of the same name fail on the HAL
  before (1875 and 2484 pixels) and pass after. After the fix the
  attract loop's lodge scene has an even lake (a screenshot, not in the
  repository) and the water is right by eye in play (2026-11-17).
- **The white wedge under the boat and the seam in the underwater
  water surface (ours, gone with the fix of 2026-11-17)**: two passes of
  the attract loop (screenshots through rcagent every 2 s, 2026-11-17,
  not in the repository) show the boat scene with the lake even under
  and beside the hull, where the capture of 2026-11-13
  (`attract-boat-after.png`) had a white wedge left of the boat, and the
  underwater scene's surface one continuous texture shrinking toward the
  horizon, where that day's capture had a band whose texture was at
  another scale, at the same camera positions. The game is unchanged, so
  both were the HAL's. The wedge is the flat-shading error above (the
  water strips are FLAT and lit). That the seam went with the same fix
  fits (each triangle of the surface brighter or darker by its own first
  vertex) but is not proven by more than the pictures.
- **Steering**: keys through QEMU's `sendkey` (DirectInput). The attract
  loop runs the Activision and Sega logos, the 3D scenes (lodge, boat,
  underwater, the fish, the cast, PRESS START BUTTON), the title, the
  "how to use the lures" pages, the ranking, the title again, and starts
  over at the Sega logo after about four minutes. Enter in a 3D scene
  skips to the next one and, at the end of them, to the title. Enter on a
  title reached that way opens the menu (ARCADE, ORIGINAL, PRACTICE,
  OPTIONS, EXIT). On a title reached from the "how to use" pages Enter
  only skips ahead, and Esc in the attract loop does nothing. In the menu
  some arrow presses get lost (the game polls): check the brighter item
  by a screenshot before Enter. EXIT ends the game cleanly, the desktop's
  mode back, `Bass_fishing` rewritten with the same bytes (2026-11-17).
  In a game or the area select Esc asks "Exit to main menu?" in a
  Windows dialog. After its Yes the title ignored Enter until the next
  round of 3D scenes (2026-11-17).

### Star Wars: Shadows of the Empire demo

**State: plays: the opening crawl, the level screen and the Battle of
Hoth level with everything drawn, at 58 to 60 frames a second** (the
reference VM and the test PC, frame dumps and GDI screenshots,
2026-12-06). LucasArts, 1997, the Battle of Hoth level, archive.org item
SHADOWS_201406, `SHADOWS.EXE`, sha256 bfd2ff35...c3090. `shadows.exe`
opens its own dialog (Direct3D HAL, 640x480x16, "Enable Fog" on), and
its Play, or the launcher `SOTE.exe`'s Create New Player, starts the
game. Everything is drawn: probe droids, snowspeeders, turrets, Echo
Base's doors, the hills.

- **What it does that matters**: it draws through execute buffers
  (ContextCreate interface 0) whose every one ends in EXIT, at
  instruction offsets up to 16660, and it clears its Z buffer through a
  write-only Lock every frame and sends no CLEAR. The runtime takes an
  instruction back from the HAL only at an offset counted from the
  command surface's start, and only a 16-bit Z buffer can be locked, so
  the HAL counts so and offers 16-bit Z alone in the device description,
  from which the demo takes its depth
  ([hal32/design.md](../hal32/design.md) 14 and 24, `d3dtest legacy`
  L1).
- **The font**: the menus' and the briefing's text comes from a 64x128
  A1R5G5B5 texture, each glyph a 6x12 quad at integer positions with its
  texel corners on pixel centres, drawn with NEAREST nine times (eight
  dark outline passes and the colour). The card took the texel left of
  or above D3D's at most such centres, so most glyphs lost or doubled a
  column or a row ("Player. Dash Rendar", "Difficulty \etting: Fasy").
  With the HAL's nudge for pre-DX7 contexts
  ([hal32/design.md](../hal32/design.md) 16 "The nudge of pre-DX7
  contexts") the select screen's player and difficulty lines match a
  simulation of D3D's arithmetic from the logged vertices and texture to
  within one pixel of 799, and the briefing reads right (GDI screenshots,
  the test PC, the 8800 GT, 2026-12-13). The RGB device is no reference
  for it: it lacks the alpha test NOTEQUAL the demo asks for (the demo
  says "Insufficient Hardware") and draws the outline passes over the
  glyphs.
- **No fog**: the level asks for no Direct3D fog (no draw with fog in a
  whole run) although its `Fog` setting is `TRUE` (`HKLM\SOFTWARE\LucasArts
  Entertainment Company\Shadows of the Empire Demo`): it is no table fog
  test.
- The machine test says "Unable to load level 4" (a level the demo
  lacks).

### Thief: The Dark Project demo

**State: runs, its main menu on the test PC (2026-12-05) and Lord
Bafford's Manor in the reference VM (2026-12-06). It asks for no fog.**
Looking Glass, the build of 1998-11-27, archive.org item
ThiefTheDarkProjectDemo, `ThiefDemo.exe`, sha256 87e3f094...e4498: a
WinZip self-extractor, no setup, a DX6 game by its readme. Its main menu
runs at 640x480x16 and Quit ends it. New Game, Skip Training, the
briefing and the loadout lead to Lord Bafford's Manor, which draws
through IDirect3DDevice3 (ContextCreate interface 2, a 16-bit Z buffer)
with no draw with fog in 3.2 million draw tokens, and the game menu's
Quit and the main menu's Quit end it. The demo has no fog to ask for:
`thiefd.exe` (its window says Thief 1.22) names no fog setting, and its
two missions carry no fog chunk among their tagged data (read on the
host, 2026-12-06). It is no table fog test.

### Unreal Tournament (GOTY)

**State: runs with its Direct3D renderer, played by hand without a
defect seen** (the reference VM, 2026-11-07). **Its OpenGL renderer runs
the intro fly-by, the window, full screen and a botmatch, gate 8.7
passed with a black flicker that is the game's own** (the reference VM,
card B, 2026-11-17), **and takes `GL_EXT_secondary_color` at GL 1.4.0**
(2026-11-27). It faults at start-up when `GL_EXTENSIONS` is 1000 to 1023
bytes long ([The `GL_EXTENSIONS` bound of the Unreal
engine](#the-gl_extensions-bound-of-the-unreal-engine)). From the games
disk. The engine is 436 (`UNREALTOURNAMENT.log`: compiled 2000-10-24).

#### Direct3D

The installed renderer (D3DDrv, DX6/7 interface), played by hand with
sound through QEMU's Sound Blaster 16 (2026-11-07). Nothing in it has
needed a driver change. Measured only beside the OpenGL renderer: the
intro fly-by's `timedemo` at 1024x768x32, 229.8 and 218.5 fps (below),
and 211.1 on the test PC (2026-11-18).

#### Unreal Tournament 436: the OpenGL renderer

- **Which renderer**: not 432's. `System/OpenGlDrv.dll` (126976 bytes,
  linked 2002-09-07, "OpenGL renderer built: VOGEL FIXME", no version
  resource) has Daniel Vogel's build string and the later renderer's
  extension list. Which release it came with is not in the file.
  `UNREALTOURNAMENT.ini` selects D3DDrv (`GameRenderDevice`) and Glide
  (`RenderDevice`). Its `[OpenGLDrv.OpenGLRenderDevice]` held only the
  six keys every renderer has: OpenGL had never run. `OpenGlDrv.ini` is
  432/436's hardware table ([Default], NVIDIA RIVA TNT PCI and AGP,
  Intel740, 3Dfx, ATI RAGE 128), read by 432 under "vendor/renderer"
  (`OpenGL.cpp:795`). Whether the 2002 renderer still reads it is not
  visible in its strings.
- **Driver**: `OpenGL32.dll` by name, GDI's `ChoosePixelFormat`,
  `DescribePixelFormat`, `SetPixelFormat`, `GetPixelFormat` and
  `SwapBuffers` by name, `wglCreateContext`, `wglCreateLayerContext`,
  `wglDeleteContext`, `wglCopyContext`, `wglGetCurrentContext`,
  `wglGetCurrentDC`, `wglGetProcAddress`, `wglMakeCurrent`,
  `wglShareLists`. No `wglSwapIntervalEXT`.
- **Entry points named** (UTF-16LE): all 336 of GL 1.1,
  `glActiveTextureARB`, `glClientActiveTextureARB`,
  `glMultiTexCoord{1,2,3,4}f{,v}ARB`, `glLockArraysEXT`,
  `glUnlockArraysEXT`, `glCompressedTexImage2DARB`,
  `glCompressedTexSubImage2DARB` (and the unsuffixed
  `glCompressedTexImage2D`, `glCompressedTexSubImage2D`),
  `glSecondaryColorPointerEXT`, `glColorTableEXT`, `glColorSubTableEXT`,
  `glGetColorTableEXT`, `glGetColorTableParameter{f,i}vEXT`.
- **Extensions** (13, stored as `_GL_...`): `GL_ARB_multitexture`,
  `GL_EXT_compiled_vertex_array`, `GL_EXT_texture_env_combine`,
  `GL_ARB_texture_env_combine`, `GL_NV_texture_env_combine4`,
  `GL_EXT_secondary_color`, `GL_EXT_texture_lod_bias`,
  `GL_SGIS_texture_lod`, `GL_EXT_texture_filter_anisotropic`,
  `GL_ARB_texture_compression`, `GL_EXT_texture_compression_s3tc`,
  `GL_EXT_bgra`, `GL_EXT_paletted_texture`. No message makes any of them
  required. "Missing function '%s' for '%s' support" switches an
  extension off when one of its functions is missing.
- **Its settings**: `UseMultiTexture`, `MaxTMUnits`, `UseS3TC`,
  `UsePalette`, `UseAlphaPalette`, `Use4444Textures`, `UseTrilinear`,
  `UseFilterSGIS`, `UseVertexSpecular`, `UseTNT`, `UsePrecache`,
  `MaxAnisotropy`, `LODBias`, `RefreshRate`, `GammaOffset`, `ShareLists`,
  `AlwaysMipmap`, `MinLogTextureSize`, `MaxLogTextureSize`,
  `MaxLogUOverV`, `MaxLogVOverU`.

#### Unreal Tournament 436 with its OpenGL renderer in the VM

The intro fly-by, a windowed start, three switches between the window
and full screen and a botmatch on DM-Turbine run right as far as
screenshots show, with multitexture off and on, at 32 and 16 bpp, and
no entry point without an implementation is called. Card B through
nv50gl.dll in the VM, 2026-11-16 (gate 8.7's evidence row in
[gates.md](gates.md)), the driver's vsync setting off and no frame
limit, sound on (SB16).

**How it is run.** `E:\Unreal Tournament\System\UnrealTournament.exe`
from rcagent with the working directory `System`, no CD needed. The
renderer is chosen in `System\UnrealTournament.ini`
(`GameRenderDevice=OpenGLDrv.OpenGLRenderDevice` instead of the
installed `D3DDrv.D3DRenderDevice`), the mode in
`[WinDrv.WindowsClient]` (`FullscreenViewportX/Y`, `StartupFullscreen`),
the renderer's own switches in `[OpenGLDrv.OpenGLRenderDevice]`. The
game writes `UnrealTournament.ini` (its `RunCount`) and
`UnrealTournament.log` at every run and an `Unreal.ngLog.*.tmp` into
`Logs` for a match. `User.ini` stayed as it was. All were put back from
the host's copy with the VM off (mtools: the listing of the game's tree
with sizes and dates and the eleven `System` ini and log files byte for
byte unchanged by the runs). Driving it: the console key (QEMU's
`grave_accent`), `timedemo 1`, `open DM-Turbine`, `exit`, Alt+Enter
between the window and full screen. The game's log is written when it
exits.

**What the renderer does with nothing in its section** (the installed
ini has only the six keys every renderer has): every switch of its own
is off, so it draws with **one texture unit**, each surface's lightmap,
fog and detail texture in passes of their own. It logs "MinLogTextureSize
= 2", "MaxLogTextureSize = 8" and, for every extension it finds, "Device
supports: ...": `GL_EXT_bgra`, `GL_EXT_texture_env_combine`,
`GL_ARB_texture_env_combine`, `GL_EXT_texture_filter_anisotropic`,
`GL_SGIS_texture_lod`, `GL_NV_texture_env_combine4`,
`GL_EXT_texture_lod_bias`, `GL_EXT_compiled_vertex_array`,
`GL_ARB_multitexture` (not found, by the same list: paletted textures,
S3TC and `GL_EXT_secondary_color` on the GL 1.1 build). It asks
`wglGetProcAddress` for `glLockArraysEXT`, `glUnlockArraysEXT` and the
multitexture entries, and `ChoosePixelFormat` gives it format 1 (24/8)
for "32 bits" and format 3 (16/0) for `FullscreenColorBits=16`. With
`UseMultiTexture=True` (and `MaxTMUnits=0`) it puts the lightmap on unit
1.

**Two things it takes from GL 1.2 without asking for an extension**
(found through the ICD's error lines, "gl: glTexParameteri: GL error
500 (GL_INVALID_ENUM) for 813d, 4", where its own log said "OpenGL
Error: GL_INVALID_ENUM" 3140 times in an intro without naming the
call):

- `GL_TEXTURE_MAX_LEVEL` on textures whose chain it ends before 1 x 1
  (the first refused call set a maximum level of 4). Refused, every such
  texture was incomplete and its unit off: the city was drawn
  untextured, the lightmap passes over plain surfaces. gl/ has
  `GL_SGIS_texture_lod` since (the same numbers, scene group `texlod`).
- `GL_CLAMP_TO_EDGE` on a 256 x 1 alpha texture it indexes by distance
  to fade detail textures out. gl/ reports `GL_EXT_texture_edge_clamp`
  since (scene `edge/clamp`).

**The texture environments it sets** (the ICD logs each new pixel
program's stages, numbers as `shader/frontend/keys.h`):

| Units | Environment | Stage operations | Used for |
| --- | --- | --- | --- |
| 1 | `GL_MODULATE` | MODULATE(texture, current) | every surface, the passes of single texturing |
| 1 | `GL_COMBINE`: `GL_INTERPOLATE` of texture and primary colour by the primary colour's alpha, alpha `GL_REPLACE` of the texture | LERP(arg0 diffuse alpha, texture, diffuse), alpha SELECTARG1(texture) | detail textures without multitexture (its "memorized" environment) |
| 2 | unit 0 `GL_MODULATE`, unit 1 `GL_COMBINE`: `GL_MODULATE` of texture and previous with `GL_RGB_SCALE` 2 | MODULATE, MODULATE2X | a surface and its lightmap in one pass (twice the lightmap's brightness: its "1x blending" off) |
| 2 | unit 0 `GL_MODULATE` on the distance alpha texture (colour kept, alpha modulated), unit 1 the interpolation by the previous unit's alpha | SELECTARG2(current) with alpha MODULATE, LERP(arg0 current alpha, texture, diffuse) | detail textures faded by distance |

No fog, no `GL_COMBINE4_NV` and no third unit in the intro or on
DM-Turbine with two units (2026-11-16): the renderer's one-pass fog (its
"highlighted" environment, previous times one minus the texture's alpha
plus the texture: combine4's `GL_ADD`, or Direct3D's
BLENDTEXTUREALPHAPM) needs the fog map on a third unit. Four units are
reported since GL 1.4.0. Whether the stock renderer then takes the
one-pass fog is not measured ([open-points.md](open-points.md)).

**Contexts.** One at a time: every switch between the window and full
screen deletes the context and creates a new one on the same window
(640x480 in the window, 1024x768 full screen, the textures uploaded
again), so `wglShareLists` is not called in the game (the editor's
viewports would, and `gltest share` covers the driver's side).

**16 bpp.** The renderer does not set a colour depth:
`FullscreenColorBits=16` only makes it ask for the 16-bit depth format
(pixel format 3), and it changes the resolution, not the depth (800x600:
the drawable stays A8R8G8B8). Starting the game also puts the desktop
back to the registry's mode. A 16-bpp run therefore needs the desktop's
registry mode at 16 bpp (`NVSET mode 1024x768x16`, which stores it with
`CDS_UPDATEREGISTRY`, and `NVSET mode 1024x768x32` afterwards): the
drawable is then R5G6B5 with depth 16 and the programs dither.

**Measured**: the game's `timedemo 1` writes a line into its log at the
end of each loop of the intro fly-by (`CityIntro`, "N frames rendered in
T seconds. Min Max Avg", the first loop includes the start). Full screen
1024x768, the second loop where there is one. The last build of
2026-11-16, five runs back to back (host load average 1.2 to 2.3):

| Renderer and switches | Desktop | Loop: frames / seconds | Average (min, max) fps |
| --- | --- | --- | --- |
| OpenGL, `UseMultiTexture=True` (two units) | 32 bpp | 14473 / 76.70, again 14606 / 76.32 | **188.7** (94.2, 437), **191.4** (95.7, 441) |
| OpenGL, the installed ini (one unit) | 32 bpp | 13634 / 78.57 | **173.5** (89.5, 422) |
| Direct3D (the installed renderer, D3DDrv on nv50hal.dll) | 32 bpp | 15002 / 65.29, again 14536 / 66.53 | **229.8** (103.3, 764), **218.5** (81.8, 743) |

On the build before the last two caps rows, the same day, with the host
under more load (2 to 4, another build ran on it), where the numbers
moved by a third between runs:

| Renderer and switches | Desktop | Loop: frames / seconds | Average (min, max) fps |
| --- | --- | --- | --- |
| OpenGL, two units | 32 bpp | 14254 / 76.61, 14233 / 76.88 | 186.1, 185.1 |
| OpenGL, one unit | 32 bpp | 11088 / 77.15 | 143.7 (51.7, 324) |
| OpenGL, two units, `UseTrilinear`, `LODBias=-0.5`, `MaxAnisotropy=8`, `UsePrecache`, `UseVertexSpecular` | 32 bpp | 12858 / 71.81 (the first loop) | 179.1 (87.6, 439), a second loop under load 118.4 |
| OpenGL, two units | 16 bpp (R5G6B5) | 13020 / 72.07 (the first loop) | 180.7 (84.9, 443) |
| OpenGL, one unit | 16 bpp (R5G6B5) | 12472 / 73.39 (the first loop) | 169.9 (87.2, 451) |
| OpenGL, two units, 800x600 | 32 bpp | 10153 / 70.52 (the first loop, under load) | 144.0 (23.8, 505) |
| Direct3D | 32 bpp | 15341 / 64.52, under load 9988 / 72.78 | 237.7, 137.2 |

The loop takes 76 to 79 s with the OpenGL renderer and 64 to 67 s with
Direct3D in every quiet run. Why is not known (the fly-by is the same
map). A botmatch on DM-Turbine (`open DM-Turbine` from the console, four
bots, the player standing where it spawned, 1024x768x32, multitexture):
the on-screen average 228.5 fps after 70 s (last second 218.7).

**Not looked at**: paletted textures (not offered: the renderer uploads
RGBA), the editor (selection mode, several viewports), what `LODBias`
and `MaxAnisotropy` change in the picture, a comparison of the two
renderers' pictures by eye ([open-points.md](open-points.md)).

#### The black flicker of lit surfaces in the fly-by (the game's own)

Seen by eye in the gate runs of 2026-11-16 and unchanged on 2026-11-17,
accepted as the game's (gate 8.7, [gates.md](gates.md)). Whole
lightmapped surfaces go dark for single frames, in bursts (16 frames of
4096 with 40 or more of 3072 sampled cells black between two lit
frames: an experiment build of nv50gl.dll read every 16th pixel of each
frame back and compared three frames in a row). The same build recorded
what the renderer uploads: in every such frame the lightmaps themselves
are dark. The renderer re-sends each changed lightmap whole with
`glTexSubImage2D` once a frame (11 to 32 of them a frame in the fly-by,
256 x 4 to 256 x 32 texels), and e.g. frame 466 has texture 247's mean
of R + G + B at 28 between 239 and 196, texture 205's at 0 between 150
and 118, frame 1061 texture 761's at 0 between 183 and 188 (the build's
upload log, not in the repository). The lightmaps are computed by the
game on the CPU, and what the driver draws is what it was given. Ruled
out on the way: waiting for the GPU after every upload (the same count),
the locked arrays (none reused: the same count), the renderer's Z trick
off (the same count), all-black uploads alone (no relation: the dark
frames' lightmaps are dim, not all zero). At 60 frames a second a light
that the game switches off for one frame at random is a hard flicker.
Whether the game's Direct3D renderer shows the same frames is not
measured (it has no such instrument), and the impression that OpenGL
flickers more than Direct3D is not explained by anything found in gl/.

#### At GL 1.4.0

The OpenGL renderer runs at every GL level as at GL 1.1, with the same
"Device supports" list and entries and no stub or new GL error (the
reference VM, card B, 2026-11-22 to 2026-11-27, the runs per level:
[history/opengl-runs-2026-11.md](history/opengl-runs-2026-11.md)). It
asks for twelve names (`GlLog` = 1): `glLockArraysEXT`,
`glUnlockArraysEXT`, the eight `glMultiTexCoord{1,2,3,4}f[v]ARB`,
`glActiveTextureARB`, `glClientActiveTextureARB`, and no compressed
entry by either name, no "Missing function" (GL 1.3.0, 2026-11-23). With
`UseS3TC=True` "Device supports" adds `GL_ARB_texture_compression` and
`GL_EXT_texture_compression_s3tc`, it logs "Trying to use S3TC
extension." and asks for `glCompressedTexImage2DARB` and
`glCompressedTexSubImage2DARB` beside the twelve. The installed packages
hold no DXT texture (the second CD's are not installed), so nothing
compressed is uploaded.

At 1.4.0 (`DM-Turbine` botmatch at 1024x768x32 from an `INI=` copy, and
`DM-Fetid`'s fogged corridors, 2026-11-27): "Device supports:
GL_EXT_secondary_color", and with `UseVertexSpecular` on a pixel program
with the colour sum ("specular add 1"). **The colour sum** in pictures
(`DM-Fetid`, fog zones, `VolumetricLighting=True` and
`UseVertexSpecular=True` in the `INI=` copy, then `UseVertexSpecular`
set False and True again in the console, capture frames, 2026-11-28):
the rocket launcher pickup in the green fog of the first corridor looks
alike, the crop's mean colour 34.5/53.0/36.2 against 34.1/52.9/36.0. The
renderer utglr 3.4: [The GL 1.4 test programs](#the-gl-14-test-programs).
On the test PC: [The bare-metal runs](#the-bare-metal-runs-on-the-test-pc).

### Unreal Tournament 2003 demo (v2206)

**State: runs with its Direct3D renderer, played by hand, the frame
drops not measured** (the reference VM, 2026-11-07). **Its OpenGL
renderer runs the demo's benchmarks and a ten-minute match, gate 8.9
passed** (the reference VM and the test PC, 2026-11-16 to 2026-11-18),
**and takes the crossbar at GL 1.4.0, its fly-by 1.5 % faster at four
texture units than at two** (2026-11-27). DX8.1, installed from the
games disk into `C:\UT2003Demo` (2026-11-07). The installer is a WinZip
self-extractor whose members are the installed tree.

#### Direct3D

- "CreateCubeTexture failed" at start: it needs mipmapped cube maps in
  its formats (fixed 2026-11-07).
- It uses software vertex processing without vertex shaders offered
  (the runtime transforms and the HAL gets XYZRHW draws).
- Played by hand (2026-11-07): right, the frame rate good most of the
  time with some drops (not measured, [open-points.md](open-points.md)).
- **With vs 1.1 advertised it takes hardware T&L, not vertex shaders**
  (the VM, 2026-11-15, the demo's own benchmarks,
  `Benchmark\flyby-antalus.bat` and `botmatch-antalus.bat`,
  1024x768x32): its draws use DX8 vertex declarations without code (odd
  handles 3..11, FVF 0) and the HAL's generated fixed-function vertex
  programs, and no XYZRHW draw is left. It creates its own ps 1.1 pixel
  shaders (5 logged, up to 73 instructions) and no application vertex
  shader (the HAL logs them, and this boot logged 20 of d3d8test's). The
  shader arena never filled. The program cache reset once ("after 160
  programs") and went on. Fly-by Antalus: 1.1 / 239.7 / 9722 fps (min /
  average / max, the minimum is the level start), no FAULT, no [E].
  The batch files return at once under COMMAND.COM (Windows programs do
  not block it): wait for `Benchmark\Results\avgfps-*.log`.
- **The botmatch** gives 131 to 136 fps (four runs, `CPU Speed=3202.7
  MHz` in its log, the fly-by 249 to 250 the same day, 2026-11-16). A run
  of 2026-11-15 reported 157.7 / 241.7 / 531.9 fps with 12 bots, which is
  not a frame rate to compare with: its log has `CPU Speed=25759.364695
  MHz` (the game's timer calibration, eight times the fly-by run's 3204
  MHz minutes before). The benchmark renders 2310 frames at a fixed step
  (77 s at 30 frames a game second) whatever the frame rate.
- **The desktop after it exits (ours, fixed 2026-11-18)**: the game's
  last frame stayed on the screen where Windows does not paint again (3
  of 3 exits on the test PC, not after its OpenGL renderer, UT 436's
  Direct3D renderer, 3DMark or the Quake-engine games). The demo destroys
  its window before it releases the device. Windows repaints the desktop
  into GDI's screen, which is the chain's back buffer after the demo's
  odd number of flips (2311). The runtime's release then flips back to
  it (flags 0x01000000, docs/ddi/runtime.md §2), and the demo's last two
  DrawPrimitives2 calls, never presented, were copied out of the render
  target's shadow over the repainted desktop. nv50.drv counts its screen
  draws while a chain exists and the HAL drops a shadow's draws that GDI
  has drawn over since (`hal32/design.md`. `d3d8test exit`: 24 of 24
  points red before, 0 after, the VM, 2026-11-18). On the test PC with
  the fix (2026-11-18): `d3d8test exit` 0 failures, the demo's Direct3D
  fly-by 238.7 fps (232.7-233.1 before), its exit leaving the desktop
  intact, the driver log without an [E] or [W] line. Not counted by
  nv50.drv: GDI drawing that goes to the DIB engine without its BitBlt
  and ExtTextOut (Output, StretchBlt, StretchDIBits, a stretched
  wallpaper). A repaint of the desktop still counts through its icons,
  labels and the taskbar.

#### Unreal Tournament 2003 demo 2206: the OpenGL renderer

`System/OpenGLDrv.dll` in the installer, linked 2003-02-17 (the build of
the demo's other DLLs), read in memory from the installer (the System
files also copied into the host for reading). The renderer is one to
choose (`RenderDevice=D3DDrv.D3DRenderDevice`, the OpenGL line commented
out in `Default.ini`).

- **Settings** (`Default.ini`, `UT2003.ini`):
  `[OpenGLDrv.OpenGLRenderDevice]` `UseCompressedLightmaps=True`,
  `UseTrilinear=True`, `UseStencil=False`, `MaxTextureUnits=8`,
  `VARSize=32` (20 in the benchmark's `MaxDetail.ini`/`MinDetail.ini`),
  `ReduceMouseLag=False`, the detail switches. The renderer's own
  properties add `DetailTexMipBias`.
- **Driver**: `OpenGL32.dll` and `GDI32.dll` by name, GDI's
  `ChoosePixelFormat`, `DescribePixelFormat`, `GetPixelFormat`,
  `SetPixelFormat`, `SwapBuffers`. It logs "Using pixel format %i" and
  "C%i RGB%i%i%i Z%i S%i". The wgl names as Unreal Tournament's, plus
  `wglAllocateMemoryNV` and `wglFreeMemoryNV`.
- **Entry points named**: all 336 of GL 1.1 (ASCII),
  `glDrawRangeElements` (GL 1.2, so from `wglGetProcAddress`),
  `glActiveTextureARB`, `glClientActiveTextureARB`,
  `glMultiTexCoord{1,2,3,4}f{,v}ARB`, `glCompressedTexImage2DARB`,
  `glCompressedTexSubImage2DARB`, and vertex buffers of three vendors:
  `glVertexArrayRangeNV`, `glFlushVertexArrayRangeNV`, ATI's object
  buffers, array objects and element arrays (`glNewObjectBufferATI` ...
  `glDrawRangeElementArrayATI`, 14 names), Apple's vertex array range
  and object (7 names).
- **Extensions** (18): `GL_EXT_bgra`, `GL_ARB_multitexture`,
  `GL_ARB_texture_env_combine`, `GL_ARB_texture_env_crossbar`,
  `GL_NV_texture_env_combine4`, `GL_ATI_texture_env_combine3`,
  `GL_ATIX_texture_env_combine3`, `GL_ARB_texture_cube_map`,
  `GL_EXT_texture_lod_bias`, `GL_ARB_texture_compression`,
  `GL_EXT_texture_compression_s3tc`, `GL_NV_vertex_array_range`,
  `GL_NV_vertex_array_range2`, `GL_ATI_vertex_array_object`,
  `GL_ATI_element_array`, `GL_ATI_map_object_buffer`,
  `GL_APPLE_vertex_array_range`, `GL_APPLE_vertex_array_object`.
- **What it requires, in its own words**: "GL_EXT_bgra not supported -
  bailing out." is the only extension it refuses to run without. The
  names are bound in groups, each group's function names stored just
  before the group's extension name (`_GL_ARB_multitexture` after its
  ten functions, `_GL_NV_vertex_array_range` after its four).
  `glDrawRangeElements` is the one name before `_GL_EXT_bgra`, so the
  bgra group holds it, and a `wglGetProcAddress("glDrawRangeElements")`
  that answers NULL makes the renderer bail out as if bgra were missing
  (inferred from the order of the strings, no call census confirms it).
  The base group (GL 1.1, the wgl and GDI functions) is required
  ("Missing symbols - aborting."). Optional, with a warning: "no support
  for combine3/4 extensions -> not all blend modes supported", "OpenGL
  renderer relies on DXTC/S3TC support for good performance.",
  "Couldn't allocate AGP memory - turning off support for
  GL_NV_vertex_array_range". Plain vertex arrays have their own stream
  class (`FOpenGLVertexStream_VA`).
- **What its code draws with** (`FOpenGLRenderInterface` method names):
  `EnableLighting`, `SetLight`, `CommitLights` (GL lighting),
  `SetDistanceFog`, `SetProjectorMaterial`, `SetShaderMaterial`,
  `SetTerrainMaterial`, `SetZBias`, `FSpecularCubeMapFace` (cube maps),
  "Unknown TexCoordSource %d" (coordinate generation), material
  combiners that run out of "stages" (multipass fallbacks).
- **Not named**: no vertex or fragment program extension
  (`ARB_vertex_program`, `NV_vertex_program`, `NV_register_combiners`,
  `ATI_fragment_shader`, ...), no `GL_ARB_vertex_buffer_object`, no
  `texture_env_dot3`, no `GL_EXT_texture_env_combine` (only the ARB
  name), no compiled vertex arrays, no anisotropy, no swap control. "The
  OpenGL renderer doesn't support running the Editor."

#### Unreal Tournament 2003 demo 2206 with its OpenGL renderer in the VM

The demo's fly-by and botmatch benchmarks on Antalus and a ten-minute
botmatch run to their end with the OpenGL renderer, the picture is
Direct3D's as far as screenshots show, and the ICD's log has no entry
without an implementation and no GL error. The fly-by is right by eye at
1x and 4x (2026-11-16). Gate 8.9 passed with the test PC's runs
(2026-11-18). A played match is not run. Card B through nv50gl.dll in
the VM, 2026-11-16, 1024x768x32, the driver's vsync setting off and no
frame limit.

**How it is run.** The benchmark batch files' command lines
(`Benchmark\flyby-antalus.bat`, `botmatch-antalus.bat`) are given to
`System\UT2003.exe` from rcagent with the working directory `Benchmark`,
plus `-ini=G21.ini -userini=G21User.ini`: copies of the installed
`UT2003.ini` and `User.ini` in `System`, the first with
`RenderDevice=OpenGLDrv.OpenGLRenderDevice` instead of
`D3DDrv.D3DRenderDevice` for the OpenGL runs and unchanged for the
Direct3D ones. The installed files are never written that way (compared
byte for byte after the runs). The game still writes `UT2003.log`,
`Benchmark\benchmark.log`, `lowframerate.log` and a file each into
`Benchmark\Results`, `Logs` and `CSVs` per run: the three logs were put
back from copies and the new files deleted (the listings unchanged). The
run script and its output are not in the repository.

**What the renderer picks.** `ChoosePixelFormat` gives it format 1 ("C32
RGB888 Z24 S8"). It logs "Device supports:" for `GL_EXT_bgra`,
`GL_ARB_texture_cube_map`, `GL_ARB_texture_env_combine`,
`GL_NV_texture_env_combine4`, `GL_EXT_texture_lod_bias`,
`GL_ARB_multitexture`, and, without S3TC (GL 1.1), "WARNING: OpenGL
renderer relies on DXTC/S3TC support for good performance." (its
textures then come uncompressed). No vertex-buffer extension is offered,
so it draws from client arrays: `glDrawRangeElements` only, no
`glBegin`.

**What it asked for that was missing** (the ICD's log line for the first
GL error of an entry), each built with a host test and a scene:

- `glEnable(GL_RESCALE_NORMAL)` (0x803A) without GL 1.2 or the
  extension: `GL_EXT_rescale_normal` is implemented and reported (the
  factor in the normal matrix's constants, `light/rescale`).
- `glTexParameteri(..., GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE)` (0x8072)
  on its cube maps without GL 1.2: taken, kept and answered while
  `GL_ARB_texture_cube_map` is reported. Nothing wraps along r
  (`cube/wrap-r`).

Before the two, the game's log had "OpenGL Error: GL_INVALID_ENUM
(UOpenGLRenderDevice::Unlock)" once a frame (2313 lines) and the picture
was already right as far as seen. After them none. No "not implemented"
line in any run.

**What it draws** (the context's last log lines, per frame of the
2310): 257 array draws in the fly-by and 322 in the botmatch, 65 K and
98 K vertices in the draws' ranges, 96 K and 149 K indices, 2.4 and 3.6
MiB of vertices copied into the ring, 29 and 76 changes of the bound
programs a frame, 81 vertex and 37 pixel programs in a fly-by (the
largest vertex program 450 instructions: its lights). In a botmatch the
program cache is reset once ("after 128 programs") and goes on.
Lighting, coordinate generation with the texture matrix, projectors and
the combine environments (MODULATE at twice, INTERPOLATE, ADD among
them) all come through the generated programs. It calls `glFinish` once
a frame.

**Frame rates** (min / average / max of the benchmark's own line, runs
back to back on the same boot, host load average 1.5 to 3.8 with a
capture viewer running, the minimum is the level's start):

| Benchmark | OpenGL, first | OpenGL, the batch kicked while the frame is made | Direct3D |
| --- | --- | --- | --- |
| fly-by Antalus | 134.2, 135.8, 133.8 | 197.1, 198.9, 196.5 | 249.5, 250.4, 249.3 |
| botmatch Antalus, 12 bots | 81.0, 80.4, 79.2 | 115.5, 115.3 | 133.2, 130.7, 133.4, 136.5 |

- **The first numbers were a wait**: a sampling profile of the guest
  (`tools/vm/eipsample.py`, 480 samples over 12 s of the fly-by) had
  47.7 % of the CPU's time in the ICD's fence wait, 10.2 % in `memcpy`
  (the vertex copies), 6.2 % in the array draw, 24 % outside the ICD.
  The wait was `glFinish`'s: with a frame's commands handed to the GPU
  only at the swap or at a glFinish, the GPU drew the frame while the
  CPU waited for it. A batch goes to the GPU after the draw that fills
  4096 words (`gl_draw_done`, 2026-11-16). The same profile then has
  15.6 % in the wait, 14.7 % in `memcpy`, 10.3 % in the draw.
- **What is left against Direct3D** (79 % of its fly-by, 86 % of its
  botmatch): the cost of copying every draw's vertices and indices, the
  rest of glFinish's wait, the swap's copy where Direct3D flips. Direct3D
  copies too (the DX8 runtime keeps this game's buffers in system
  memory, and `hal32/d3d/draw.c` `copy_streams` copies each draw's range
  into its ring, indices inline), only more cheaply: an SSE2 copy without
  a read-back, reuse within one DrawPrimitives2 call, bindings kept. The
  measurements, and the removal of gl/'s read-back after each copy:
  [OpenGL against Direct3D: where the time
  goes](#opengl-against-direct3d-where-the-time-goes).
  `GL_NV_vertex_array_range` is not offered ([roadmap.md](roadmap.md)
  item 2).
- A screenshot taken through GDI during a run costs frames: runs with
  four to six screenshots gave 113 to 152 (OpenGL) and 198 to 211
  (Direct3D) in the fly-by. The table's runs have none.

**The picture.** Screenshots of both renderers at about the same places
of the fly-by and of the botmatch (the same bots at the same spots: the
benchmark is deterministic by frame) show the same lighting on terrain,
rocks, trees and players, the sky, the beams, the pickups' glow and the
name tags, and nothing missing, black or untextured in some thirty
screenshots (not in the repository). Not looked at pixel by pixel (the
frames are not the same instants), not in motion, no menu, no played
match, no other map, not 16 bpp, not a window.

**Ten minutes.** The botmatch's command line without `-benchmark` (real
time, sound on, the attract camera following the twelve bots) for 610
s, ended with `exit` at the console: 73938 frames (121 a second), each
swap copied, none dropped, 27.4 million array draws, 5.6 million
program changes, the program cache reset twice. No GL error, no entry
without an implementation, no `FAULT`, no fence timeout, no `[E]` line
of the core. Ten screenshots a minute apart show the match, the kill
messages and the spectator's bar. The same without the read-back after
each vertex copy: [OpenGL against
Direct3D](#opengl-against-direct3d-where-the-time-goes) (136 frames a
second).

#### At GL 1.4.0

The OpenGL renderer runs at every GL level as at GL 1.1, with the same
"Device supports" list and entries, `glDrawRangeElements` by its core
name, no stub and no GL error (the reference VM, card B, 2026-11-22 to
2026-11-27, the runs per level:
[history/opengl-runs-2026-11.md](history/opengl-runs-2026-11.md)). With
S3TC its warning is gone and the fly-by runs 4.6 % faster
([S3TC](#s3tc-in-the-opengl-programs)). At 1.4.0 it logs "Device
supports: GL_ARB_texture_env_crossbar". **The fly-by at two and four
units** (`GlTexUnits` = 2 in `HKLM\Software\W98NV50\nv50`, the load line
"GlTexUnits: at most 2 texture units" in the ICD's log, then deleted,
runs alternated back to back on a quiet host, load average about 1, the
tab's vsync off, 2026-11-27): four units **216.97, 214.22, 213.90,
213.73, 214.00 fps** (mean 214.6), two units **211.41, 211.42, 211.46,
211.61, 211.31** (mean 211.4). Four units are 1.5 % faster. The renderer
asks for up to eight (`MaxTextureUnits=8`). No GL error in either. Under
forced FSAA and with transparency antialiasing:
[forced FSAA](#forced-fsaa-in-the-opengl-games),
[transparency antialiasing](#transparency-antialiasing). On the test PC:
[The bare-metal runs](#the-bare-metal-runs-on-the-test-pc).

## OpenGL demos and test programs

**How they are run.** Card B through nv50gl.dll in the reference VM,
the driver's vsync setting off unless a section says otherwise, sound on
(SB16). Each run: started from rcagent as in
[tests/games.md](../tests/games.md), played or watched for about a
minute, quit. What a program logs as a stub (`<name> not implemented`,
once per process) or as a GL error (`<entry>: GL error ...: <the
arguments or the reason>; the first from this entry`) is the ICD's
debugcon output between the program's start and its end, with COM1
beside it. `GlLog` = 1 logs every `wglGetProcAddress` name. No run
logged a `FAULT`, an `[E]` line or a fence timeout. The pictures (capture
frames and GDI screenshots) are judged by eye. The downloads, their
sources and checksums, the scripts, logs and pictures are not in the
repository. The demos and the NeHe lessons were run with the ICD at each
GL level from 0.9.0's 1.1 subset to 1.4.0 (2026-11-20 to 2026-11-28),
the GL 1.4 test programs at 1.3.0 and 1.4.0: the runs level by level
are in
[history/opengl-runs-2026-11.md](history/opengl-runs-2026-11.md), and
which of the 0.9.0 ICD's stubs each called is there too.

Under host load (the stage builds of `make test`, load average 4 to 5)
the guest misses frame slots: `ddtest`'s frame limit by time falls
short, within the tenth its check allows ([testing.md](testing.md)
`ddtest`), and `gammatest` lost one info line. On a quiet host all six
gates pass with their usual counts (2026-11-27).

### The Serious Sam demos

**State: The First Encounter (1.00c) and The Second Encounter demos
start and reach play at every GL level to 1.4.0 with no stub called and
no GL error, gate 8.8 passed on them** (the reference VM, card B,
2026-11-21 to 2026-11-27, gate 8.8 2026-12-03), **The Second Encounter
also played on the test PC** (2026-11-30). The revolver's flash and the
dips with vsync are not drawing defects (below).

- **The First Encounter**: the intro fly-by, the menu, a new game on Easy
  (Karnak) for a minute, quit (the AfterSam advertisement window
  follows). "640x480xDesktop ICD fullscreen", format 1 (32 bpp, depth 24,
  stencil 8). `SeriousSam.log` has "OpenGL context created:" with the
  driver's `GL_VENDOR`. One texture logs "level 0 now 1x1: the other
  levels must be given again" (21 lines on the 0.9.0 ICD, which lacked
  `glGetTexLevelParameteriv`).
- **The Second Encounter**: the intro, the menu, a new game on Easy
  (Palenque, under water) for a minute, quit. Format 1, no texture level
  line.
- **What the engine asks for**: six `wglGetProcAddress` names (The First
  Encounter) and seven (The Second) with `GlLog` = 1, at every level. It
  takes its `EXT` entries from `OPENGL32.DLL` by `GetProcAddress`, so at
  1.4.0 it takes no 1.4 name. The Second Encounter asks for
  `wglGetExtensionsStringARB` at start and gets it since the multisample
  formats. Its GL 1.2 core names: [What the programs ask of the GL
  version](#what-the-programs-ask-of-the-gl-version). With S3TC (texture
  quality 33), with the multisample formats and with transparency
  antialiasing: [S3TC](#s3tc-in-the-opengl-programs),
  [multisample formats](#multisample-pixel-formats-in-the-opengl-programs),
  [transparency antialiasing](#transparency-antialiasing).

#### The Serious Sam demos: the revolver's flash and the dips

**Neither is a drawing defect.** The flash of The First Encounter's
revolver is drawn, and drawn right, in exactly one frame a shot, as the
engine does it on any driver. At the 315 frames a second the game runs
without vsync that frame lasts about 3 ms, a fifth of a refresh, and the
copy without vsync puts at most a band of it on the screen, often none.
The dips of The Second Encounter at 1024x768 with vsync were mostly the
swap's poll stepping over the 0.47 ms blank (up to 0.44 % of the frames
shown for two refreshes, one every four seconds). The swap copies just
after a blank it stepped over since (0.02 to 0.04 %). A one-time log
line that the engine's shadow maps made the ICD say again and again cost
2 ms each time in the VM. It is said once a context. The S3TC encoder
plays no part at the settings played with, and at texture quality 33 it
lengthens the level's start, not play. The demos were played by hand
and the flash and the dips reported (2026-11-25), and investigated the
same day in the reference VM with card B: the build of that day and the
builds of the GL 1.1 completion, GL 1.3.0 and S3TC, each `nv50gl.dll`
put in in turn, host load average 1.5 to 2.4 with a capture window open
(the conditions of the play). Logs, captures, scripts and the profiling
build are not in the repository.

**The settings played with** (each demo's
`Scripts\PersistentSymbols.ini` against the installed one): The First
Encounter at 1024x768, its custom video setup with texture quality 22
(32 bits, nothing compressed), fine effect textures and sharper
filtering, vsync left off (`ogl_iVSyncsToWait` 0). The Second Encounter
at 1024x768x32, its "quality" preset then custom: texture quality 00
(the engine's "optimal": no compressed format), anisotropy 4, LOD bias
-0.5, `gap_iSwapInterval` 1 (vsync), fine shadows and a larger shadow
cache.

**The flash** (the Serious Engine 1.10's source, `PlayerWeapons.es`
`ControlFlareAttachment`, and The First Encounter 1.00c measures the
same): a shot marks the flare to be added. The next rendered frame
stretches the flare model at the muzzle to its size, with a random roll,
and marks it for removal, and the frame after that stretches it to
nothing. The flash is in one rendered frame whatever the frame rate.
The First Encounter calls `wglSwapIntervalEXT(0)` (the ICD's "swap rule:
no wait ... interval 0") and draws Karnak's first hall at 312 to 318 fps
(swap counts over 26 and 51 s). Fire clicked twelve times a run through
rcinput.vxd, every frame of the capture device (30 a second) counted for
near-white pixels around the muzzle:

| Run | Flashes on the captured frames |
| --- | --- |
| as played: no vsync, about 315 fps | 0 to 4 of 12 shots a run, each a horizontal band of the flash with the next frame's picture below it (the copy tears) |
| the tab's frame limit at 20 fps (`NVSET fps 20`) | the whole flash, a yellow star around the muzzle, on two captured frames (50 ms) |
| the tab's vsync on | 4 of 12 whole (one refresh, and the capture sees every other refresh) |
| `ogl_iVSyncsToWait 1` in the game's `PersistentSymbols.ini` | swap interval 1 (the ICD's "swap rule: vsync"), 2 of 12 whole |
| the four builds, no vsync | the same in each: 308 to 318 fps, 1, 1, 4 and 2 bands |

The ICD draws the flash with the game's blend and the weapon's depth
range as GL says. What is seen of it is how long its one frame stays on
the screen. It shows as on the cards of 2001, at 60 to 100 fps, with
vsync: `ogl_iVSyncsToWait 1` in The First Encounter's console,
`gap_iSwapInterval 1` in The Second's, or the tab's vsync on, or with a
frame limit. Texture compression does not enter (quality 22 compresses
nothing). Forced FSAA was not run (it lowers the frame rate, the flash
stays one frame). Nothing changed in the driver.

**The dips** (The Second Encounter at the settings above, its auto demo
"Sierra de Chiapas" playing from the menu, about four minutes a run, a
profiling build of `nv50gl.dll` that logged every frame over 20 ms with
what the program did in it): a frame takes the program 4 to 6 ms (CPU
and GPU, and it calls `glFinish` twice a frame), and the swap waits for
the blank. The frames shown for more than one refresh:

- **The swap's poll stepped over the blank: 26 and 62** in two runs of
  10280 and 14179 frames (0.25 and 0.44 %, one every 3.8 s in the
  second), the program 4 to 6 ms in each. The poll reads the line
  counter every 12 us. Across the blank one read took 0.06 to 2.7 ms
  (median 0.86): the thread lost the processor on the way back from the
  VxD. `gldemo` with vsync alone misses none in 3599 frames. With the
  late copy (`gl/design.md` 6): 3, 6, 4 and 7 in four runs of about
  16500 frames (0.02 to 0.04 %), and 54 to 76 copies a run went just
  after the blank (0 to 57 lines, median 8: within the picture's top
  5 %). The window's count line, without the profiling: 53 of 10211
  swaps missed their blank on the build of the report, 3 of 16402 on the
  build with both changes, with 64 copies just after it.
- **The program over a refresh: 4 to 9 a run** (0.03 to 0.05 %, the
  profiling build's own lines add to the later runs): frames that make
  textures, 70 small textures with 70 `BO_ALLOC`s (4.1 of 11.4 ms), 233
  images with 59 allocations (3.8 and 2.2 ms), and frames in which the
  engine gives its 1x1 shadow maps again (`glTexImage2D` of `GL_RGB8`,
  1x1, into a texture it deleted and made anew), each call 1 to 2.5 ms:
  up to 1.6 ms in a `BO_ALLOC` while the GPU is busy, and about 1.8 ms
  in the ICD's one-time line "level 0 now 1x1: the other levels must be
  given again", said once a texture and so for every new texture object
  (27 times in four minutes), written to the VM's debug port. That line
  is said once a context since (`gl/design.md` 8).
- **The level's start: about 25 frames of 50 to 140 ms**, in which the
  engine uploads its textures (100 to 450 images and up to 8 MB of
  buffers a frame, "All textures reloaded"), before play.
- **No S3TC**: quality 00 picks no compressed format, and no "encoded"
  line is logged. At quality 33 (`GL_COMPRESSED_RGBA_ARB` for every
  texture, its alternate compression) the context encodes 23413 K texels
  in 2755 ms, almost all at the level's start (its slow frames 5.6 s in
  all against 2.8 s), and play keeps the same counts (6 polls, 5 program
  frames, 16485 frames).

### The Quake III-engine demos

**State: the Jedi Knight II, Elite Force (single player and
Holomatch), Soldier of Fortune II, Medal of Honor and Alice demos start
and reach play at every GL level to 1.4.0 with no stub called, gate 8.6
passed on them** (the reference VM, card B, 2026-11-21 to 2026-11-27,
gate 8.6 2026-12-03). **Soldier of Fortune II was also played on the
test PC** (2026-11-30). Jedi Knight II and Soldier of Fortune II take
the point parameters at 1.4.0, Soldier of Fortune II also the secondary
colour, and with `r_ext_multisample 4` it draws antialiased through a 4x
pixel format. The GL errors left are the games' own (below).

**The array-lock errors.** Jedi Knight II, Elite Force (single player),
Soldier of Fortune II and Medal of Honor each log `glLockArraysEXT: GL
error 501 (GL_INVALID_VALUE): first 0, count 0` and then
`glUnlockArraysEXT: GL error 502 (GL_INVALID_OPERATION): no lock held`
once: a lock of no elements, which `GL_EXT_compiled_vertex_array`
refuses (Mesa gives the same error), and the unlock that follows it
without a lock. The games' own error, not the driver's, and the pictures
are not affected. The errors follow the run (what the first frames
draw), not the GL level: Elite Force Holomatch logged them in two of
four runs on the 1.2.1 build and in none of three on a 1.1.0 build of
the same session, and Jedi Knight II at 1.4.0 logged none in one run.

**Quitting.** The Alice demo takes no `quit` from its console. The
agent's `wait` on Alice, Jedi Knight II and Elite Force did not return
(2026-11-23, not traced: `docs/history.md` "Decision log" 2026-11-29).
Alice ends on `rcremote kill`.

#### Star Wars Jedi Knight II: Jedi Outcast demo

- **Runs** (single player): the menu, `map demo` (the demo's only map:
  the opening crawl, the first room, the landing bay, play to the first
  checkpoint). Format 3 (16 bpp, depth 16) with the `r_colorbits 16` its
  `jk2config.cfg` holds (format 1 at 32, `GLW_ChoosePFD( 16, 16, 0 )`).
  `qconsole.log`: "...using" `GL_EXT_texture_env_add`,
  `GL_EXT_texture_filter_anisotropic`, `GL_EXT_texture_edge_clamp`,
  `WGL_EXT_swap_control`, `GL_ARB_multitexture`,
  `GL_EXT_compiled_vertex_array`. It compresses by default with S3TC
  ([S3TC](#s3tc-in-the-opengl-programs)).
- **At 1.4.0** it prints "...using GL_EXT_point_parameters" (not found
  before) and no "bad getprocaddress". **Snow (point parameters)**: the
  demo's map has three `fx_snow` entities of 2000 flakes, and snow falls
  in the landing bay at the start (Esc past the crawl and the
  cutscene). With the driver the flakes are points whose size falls with
  distance, from one pixel far off to three or four close by. Without
  the point-parameter rows ("...GL_EXT_point_parameters not found")
  every flake is a square of one size (capture frames, A/B against a
  test build without the rows, 2026-11-28).
- **Its colours and brightness.** The capture device delivers the main
  menu in the right colours: its frame as capd keeps it (`latest.jpg`)
  and `capshot.py --raw` have a mean colour of 38, 47, 137 over the
  picture, where the GDI screenshot has 22, 27, 71. The green title and
  magenta background once seen came from `capshot.py`'s plane
  swap, which took this dark-blue frame for a swapped one (115, 52, 179,
  the border 128, 0, 128). Its test is a gamut check since
  ([environment.md](environment.md) 5.14). The capture is brighter than
  the screenshot because of the engine's overbright ramp: the game sets a
  ramp that reaches full at 128 (COM1: `gamma set: a ramp (R 0000 ffff
  ffff ... at 0/128/255)`) and draws the frame at half, so the screen
  shows twice what GDI reads back (in play 33, 32, 68 on the capture
  against 21, 20, 33). `qconsole.log`'s "GAMMA: hardware w/ 0 overbright
  bits" is printed at renderer start before the ramp is chosen.
  `gfxinfo` afterwards says "1 overbright bits". With `+set
  r_ignorehwgamma 1` the game says "GAMMA: software w/ 0 overbright
  bits" at start and in `gfxinfo`, sets no ramp (no `gamma set` line on
  COM1), brightens its frame itself, and capture and screenshot agree
  (menu 38, 46, 139 and 43, 53, 128, in play 21, 21, 45 and 28, 27, 46).
  Mean colours over the 4:3 picture, the capture's at 1440x1080, the
  reference VM, 2026-11-21. The ramp reaches the LUT as the game gives it
  (`core/disp/design.md` 10).

#### Star Trek Voyager: Elite Force demo

- **Single player** (`stvoy.exe`): the menu, `+map borg1`, the briefing
  text, the opening cutscene, the level. Format 1. "...using"
  `GL_ARB_multitexture`, `GL_EXT_compiled_vertex_array`,
  `GL_EXT_texture_env_add`, `WGL_EXT_swap_control`. `GL_S3_s3tc` (until
  S3TC was reported) and `WGL_3DFX_gamma_control` not found. The two
  array-lock errors.
- **Holomatch** (`stvoyHM.exe`, in the same install): `+map hm_borg2`,
  the arena, format 1, the array-lock errors in some runs.
- It takes no 1.4 name.

#### Soldier of Fortune II demo

- **Runs** (single player): the menu, Single Player, Colombia: Temple
  Ruins (`+map demo_col3`): the jungle, and `+map demo_liner1`: the
  ship's deck in the rain. Format 1. "GAMMA: hardware w/ 1 overbright
  bits". Not found with the 0.9.0 ICD: `GL_ARB_multisample`,
  `GL_ATI_pn_triangles`, `GL_EXT_point_parameters`,
  `GL_EXT_secondary_color`, `GL_NV_fence`, `GL_NV_register_combiners`,
  `GL_NV_vertex_array_range`. The two array-lock errors. With its format
  cvars set it compresses ([S3TC](#s3tc-in-the-opengl-programs)). Its
  multisampling through `r_ext_multisample`, and its frame rate with a
  format's samples: [Multisample pixel
  formats](#multisample-pixel-formats-in-the-opengl-programs).
- **At 1.4.0**: "...using GL_EXT_secondary_color", "...using
  GL_EXT_point_parameters", "Secondary color: enabled", "Point parameters
  :enabled", `glSecondaryColor*EXT` asked. **Snow (point parameters)**:
  `demo_liner1` is the ship's deck in its own rain (a
  `worldeffect_command` "rain init 3000", drawn as streaks). `r_we snow
  init 1000` in the console adds snow, and `r_we rain remove` then `r_we
  snow init 5000` more: small light points against the sky and the deck
  (`demo_col3` has no `_outside` brushes, so `r_we snow init 1000` draws
  nothing there). Without the point-parameter rows the flakes look alike
  at these distances. On that test build `r_we snow init 5000` ended the
  game twice with an invalid page fault in `SOF2.EXE` at 0167:100b599b (a
  write in its weather code's grid of cells, the ICD's log clean). With
  the driver it ran (one run, capture frames, 2026-11-28).

#### Medal of Honor: Allied Assault demo

- **Runs** (single player): the menu (the OSS office), `+map m3l3`: the
  briefing, the level's first trench, the trench's help picture. 800x600,
  format 1. "...using" multitexture, CVA, `GL_EXT_texture_env_add`,
  `WGL_EXT_swap_control`, "...ignoring GL_EXT_texture_env_combine".
  `qconsole.log`: "glDrawPixels w/ BGR: 303952 clocks", "w/ RGB: 305902
  clocks", "DrawBackground: using glDrawPixels with BGR data". Its own
  timing decides which: on another run it took RGB (309346 against
  308790 clocks). `glDrawPixels` and `glPixelZoom` were stubs in 0.9.0.
  The two array-lock errors.
- **Its glOrtho error** is `glOrtho(0, 0, 0, 0, -1000, 1000)` once at
  renderer start (`l 0.000, r 0.000, b 0.000, t 0.000, n -1000.000, f
  1000.000` in the error line): left equal to right, which GL 1.1
  answers with GL_INVALID_VALUE (Mesa too), from the game's
  `DrawBackground` timing before it knows the window's size. The menu,
  the briefing and the loading screens draw right (capture frames, the
  reference VM, 2026-11-21).
- **At 1.4.0** its info text has 44 "GL_EXTENSIONS:" lines (about 2.2 KB
  through its 4096-byte `vsprintf`). It takes no 1.4 name. With S3TC
  reported it uses both compression names, but the demo's paks hold no
  `.dds` file ([S3TC](#s3tc-in-the-opengl-programs)).

#### American McGee's Alice demo

- **Runs**: the EA and Rogue logos, the menu, a new game on Easy: the
  intro in the engine, the first level (`+map d_gvillage`). Format 1 with
  the `r_colorbits 32` its `config.cfg` holds (format 3, 16 bpp, depth
  16, no stencil, in a run with the 0.9.0 ICD). No GL error.
- **At 1.4.0**: 44 extension lines in its info text, no 1.4 name taken.

### GLQuake, Half-Life: Uplink and Unreal

**State: GLQuake 0.97 and the Half-Life: Uplink demo run at every GL
level to 1.4.0 with no stub called and no GL error. Unreal's demo has no
OpenGL renderer and is not run** (the reference VM, card B, 2026-11-21 to
2026-11-27).

- **GLQuake 0.97** with the Quake shareware 1.06 data (`id1\pak0.pak`,
  run without complaint). GLQuake sets 640x480x16 and gets format 1
  (R5G6B5, depth 24, stencil 8). It asks `wglGetProcAddress` for
  `glColorTableEXT` (NULL: no paletted textures). `timedemo demo1` (969
  frames, 640x480x16 full screen), typed in the console: 709 to 722 fps
  in three runs, the console's slide covering part of the first frames,
  and 946 to 951 after `scr_conspeed 99999` (host idle but for the VM,
  2026-11-21). At 1.4.0 with the tab's vsync off (`nvset vsync off`):
  704.7, 708.7 and 704.0 fps, the 1.3.0 build back to back 708.0 and
  709.3 (2026-11-27). At the vsync setting "application" the ICD's
  default interval 1 gives 59.5 fps. Its setup finds the Quake folder by
  itself and copies 3dfx's MiniGL `opengl32.dll` beside `glquake.exe`,
  which would replace Windows' `opengl32.dll` and with it nv50gl.dll (its
  checkbox takes neither clicks nor keys).
- **Half-Life: Uplink** (`hldemo.exe -gl`, the renderer chosen in
  Configuration > Video > Video modes > OpenGL, or `hldemo.exe -gl
  -console +map hldemo1`): a new game on Easy, the first corridor.
  Format 1 (R5G6B5, depth 24, stencil 8) at 640x480x16. No entry asked,
  no GL error. Its first choice of OpenGL in Video modes opens Internet
  Explorer on its "3D info site".
- **Unreal (1998)** has no freely distributed demo of its own. The demo
  bundled with Sound Blaster Live! cards ("Unreal Special Edition")
  carries `GlideDrv`, `SGLDrv` and `SoftDrv` only (`Default.ini`:
  `GameRenderDevice=SoftDrv.SoftwareRenderDevice`), no OpenGL renderer.

### The NeHe lessons

**State: 46 of the 48 lessons open a window and draw what the lesson
describes with no stub called, lesson 32's picking hits, lesson 41 draws
its fog at GL 1.4.0, lesson 46 draws antialiased through a 4x pixel
format** (the reference VM, card B, 2026-11-21 to 2026-11-27). The
Visual C++ builds of lessons 1 to 48, from the Wayback Machine's copies
of `nehe.gamedev.net/data/lessons/vc/`, run from the CD image with the
lesson's folder as working directory, the "Start FullScreen?" box
answered No, a GDI screenshot after 6 s, Esc.

Each draws what the lesson describes, judged by eye from the
screenshots: the display lists (12), the bitmap, outline and textured
outline fonts through `wglUseFontBitmaps` and `wglUseFontOutlines` (13,
14, 15), the 2D font (17), the line game (21), the bump mapping with
`glPixelTransferf` (22), the token and extension list (24, which lists
the version with the driver's name and release and the 43 names at
1.4.0), the radial blur through `glCopyTexImage2D` (36), the cel shading
with a 1D texture (37), the physics text (39), the FreeType text (43),
the lens flare (44). The pixel format is 3, and 1 for 26, 27 and 29.

| Lessons | What the ICD logs besides the start and end |
| --- | --- |
| 1-18, 20, 22-29, 31-40, 42-45, 48 | nothing |
| 19, 21 | `glHint` for point and line smoothing "kept, not followed". 21 does not end on Esc and is closed with WM_CLOSE |
| 30 | `glRotatef: GL error 502 (GL_INVALID_OPERATION): between glBegin and glEnd`: the lesson's own error (a `glRotatef` inside a `glBegin` in its display list) |
| 41 (volumetric fog) | it requires `GL_EXT_fog_coord` (its own check, no message) and quits before its window without it. At 1.4.0 it takes `glFogCoordfEXT`, opens and draws its tunnel with orange fog at the far end |
| 46 (FSAA) | it asks for `WGL_ARB_multisample`, draws without it and calls `glEnable(GL_MULTISAMPLE_ARB)` regardless, which GL answers with GL_INVALID_ENUM without `GL_ARB_multisample` and takes from GL 1.3.0 on (1.3's `GL_MULTISAMPLE`, kept without effect then). With the multisample formats it draws antialiased: [Multisample pixel formats](#multisample-pixel-formats-in-the-opengl-programs) |
| 47 (Cg) | does not start: `cgGL.dll` is not on the machine (Windows' "Error Starting Program") |

**Lesson 32's picking hits.** Clicks aimed at its moving targets from
the capture device's latest frame (a red blob's position and speed in
two frames 0.15 s apart, a click through rcagent where it will be, since
a GDI screenshot takes 2.4 s, too slow to aim) score a hit: "Score: 1"
in the lesson's status line after 17 clicks. Four runs with about 70
clicks in all log no GL error (the reference VM, 2026-11-21). The
selection path itself is judged by the scene `select/pick`.

### The GL 1.4 test programs

**State: the games of the set and utglr 3.4 start and reach play at
GL 1.3.0 on their older paths and at 1.4.0 on their 1.4 paths, with no
stub called and no GL error** (the reference VM, card B, 2026-11-25 and
2026-11-27). Each looks for a 1.4 name, goes without it at 1.3.0 and
takes it at 1.4.0: the fog coordinate (Tribes 2, ThinkTanks, Marble
Blast), the secondary colour (IL-2, utglr), the point parameters
(FlightGear), the crossbar (the UT2004 demo), and utglr also multiple
draws, mipmap generation and four units. utglr 3.7 does not load on
Windows 98. Installing and driving each:
[tests/games.md](../tests/games.md).

Each was installed, started with `GlLog` = 1 (every `DrvGetProcAddress`
logged), driven to a level or scene for a minute and ended, at 1.3.0
with the driver's vsync at "application" (the build with S3TC and the
multisample formats, the 1.4 rows not in the string, 2026-11-25) and at
1.4.0 (2026-11-27). The 1.4 names each looks for come from its log and
a read of its binaries (`strings`, ASCII and UTF-16). The pictures are
capture frames A/B against a test build of the same source without the
extension's rows in `caps.c`, so that the program takes its older path
(the reference VM, card B, 2026-11-28).

| Program | What ran | Renderer, pixel format | The 1.4 names it looks for (where seen) | Entries asked at 1.3.0 (`GlLog` = 1) | At 1.4.0 |
| --- | --- | --- | --- | --- | --- |
| Tribes 2 (build 25034) | Training, Charybdis: the fly-in over the fogged hills. Shi-Draconis Alpha: a tower in red fog | OpenGL (`$pref::Video::displayDevice`), 800x600x32 full screen, format 1 (its first window R5G6B5, the second A8R8G8B8) | `GL_EXT_fog_coord`, `glFogCoordfEXT`, `glFogCoordPointerEXT` (`Tribes2.exe`). Its prefs leave the fog-coordinate path on (`TexturedFog` 0, `disableEXTFogCoord` 0) | the multitexture entries (`glActiveTextureARB`, `glClientActiveTextureARB`, `glMultiTexCoord2fARB`, `2fvARB`, `3fvARB`), `glLockArraysEXT`, `glUnlockArraysEXT`, the seven `glCompressedTex*ARB`, `wglSwapIntervalEXT` | `glFogCoordfEXT`, `glFogCoordPointerEXT` (17 names) |
| ThinkTanks demo | the trial screen, a new player, target practice | 800x600x32 full screen, format 1 | `console.log` "OpenGL Init: Disabled Extensions": `EXT_paletted_texture`, `NV_vertex_array_range`, `EXT_packed_pixels`, **`EXT_fog_coord`**, `3DFX_texture_compression_FXT1`, "NPatch tessellation". `glFogCoordfEXT`, `glFogCoordPointerEXT` (`ThinkTanks.exe`) | as Tribes 2 without `3fvARB` | "Enabled Extensions": `EXT_fog_coord`, "ARB_multitexture (Max Texture Units: 4)". `glFogCoordPointerEXT` asked |
| Marble Blast demo 1.3 | the menu, the first level, the marble rolled, the level demo | 800x600x32 full screen, format 1 | the same "Disabled Extensions" list, `EXT_fog_coord` in it (its executable is UPX-packed, not read) | as ThinkTanks | as ThinkTanks |
| IL-2 Sturmovik demo 1.0 | the menus, View Objects: an I-16 in 3D, the P-39N zoomed in | OpenGL (its setup's default), 1024x768x32 full screen, format 1 | `GL_EXT_secondary_color`, `glSecondaryColorPointerEXT`, `glSecondaryColor3ubvEXT` (`il2_core.dll`). `conf.ini` has `TexFlags.SecondaryColorExt=1`, `Specular=2` | `glActiveTextureARB`, `glMultiTexCoord2fARB`, `glLockArraysEXT`, `glUnlockArraysEXT` | `glSecondaryColor3ubvEXT`, `glSecondaryColorPointerEXT`. Two of its six pixel programs with the colour sum |
| FlightGear 0.9.8a | San Francisco's runway at dusk and at midnight with `--enable-distance-attenuation`: the runway lights as dots | GLUT window, drawable 1024x753, format 1 | `GL_EXT_point_parameters`, `GL_ARB_point_parameters`, `glPointParameterfEXT`/`ARB`, `glPointParameterfvEXT`/`ARB` (`fgfs.exe`, whose extension table names most other 1.4 names too) | none | `glPointParameterfEXT`, `glPointParameterfvEXT` |
| UT2004 demo 3334, OpenGLDrv | `DM-Rankin` with four bots, joined | 800x600x32 full screen, format 1 | `GL_ARB_texture_env_crossbar` (`OpenGLDrv.dll`'s `SUPPORTS_GL_ARB_texture_env_crossbar`). `UT2004.log` "Device supports" `GL`, `GL_EXT_bgra`, `GL_ARB_texture_compression`, `GL_EXT_texture_compression_s3tc`, `GL_ARB_texture_cube_map`, `GL_ARB_texture_env_combine`, `GL_NV_texture_env_combine4`, `GL_EXT_texture_lod_bias`, `GL_ARB_multitexture`, `GL_ARB_multisample`, `GL_EXT_texture_filter_anisotropic`, `WGL_EXT_swap_control` | `glActiveTextureARB`, `glClientActiveTextureARB`, the eight `glMultiTexCoord{1,2,3,4}f[v]ARB`, `glCompressedTexImage2DARB`, `glCompressedTexSubImage2DARB`, `glDrawRangeElements`, `glSampleCoverageARB`, `wglGetSwapIntervalEXT`, `wglSwapIntervalEXT` | "Device supports: GL_ARB_texture_env_crossbar", plays |
| Unreal Tournament 436, utglr 3.4 | `DM-Turbine` botmatch | 1024x768x32 full screen, format 1. "2 Texture Mapping Units found" at 1.3.0 | `GL_EXT_multi_draw_arrays`, `GL_EXT_secondary_color`, `glMultiDrawArraysEXT`, `glMultiDrawElementsEXT`, `glSecondaryColorPointerEXT`, `UseMultiDrawArrays` (`OpenGLDrv.dll`). The log prints `GL_EXTENSIONS` whole | the stock renderer's twelve and the two compressed `ARB` entries | "Device supports" `GL_EXT_secondary_color`, `GL_SGIS_generate_mipmap`, `GL_EXT_multi_draw_arrays`, "4 Texture Mapping Units found", `glMultiDrawArraysEXT` asked |

utglr 3.4's "Device supports" at 1.3.0: `GL_EXT_bgra`,
`GL_ARB_texture_compression`, `GL_EXT_texture_compression_s3tc`,
`GL_EXT_texture_env_combine`, `GL_ARB_texture_env_combine`,
`GL_EXT_texture_filter_anisotropic`, `GL_NV_texture_env_combine4`,
`GL_EXT_texture_lod_bias`, `GL_EXT_compiled_vertex_array`,
`GL_ARB_multitexture`.

- **utglr 3.7 and Windows 98.** utglr 3.7's `OpenGLDrv.dll` (2010) says
  subsystem 5.0 in its PE header (3.3 and 3.4 say 4.0). Windows 98 does
  not load it: "Failed to load 'OpenGLDrv': Can't find file for package
  'OpenGLDrv'", and the game falls back to `SoftDrv` without loading the
  ICD. 3.4 (2007, the C runtime linked in) loads and draws. 3.3 imports
  `MSVCP60.dll`. Both name the same multi-draw and secondary-colour
  switches.
- **`EXT_packed_pixels`**: the Torque games list it among their disabled
  extensions. The name is left out of the string by decision
  ([history.md](history.md), 2026-11-23), and they take no other path for
  it.
- **IL-2** does not end on WM_CLOSE: it quits through its menus or on
  `rcremote kill`.
- **Tribes 2, fogged buildings (fog coordinate).** The distance fog over
  the hills looks as a fog should. Shi-Draconis Alpha (red fog from 250
  to 550 units) with the free camera placed 200 and 300 units north of
  the tower `dtowr1.dif`, looking at it: the tower and its platform fade
  into the fog with distance as the terrain does. Without
  `GL_EXT_fog_coord` (the engine's other fog path) the frames match: the
  tower's mean colour 56.4/3.6/2.1 against 56.5/3.6/2.1 (of 255) at 200
  units.
- **IL-2 Sturmovik, specular (secondary colour).** View Objects, the
  P-39N-1 zoomed in under its sky: with the driver two of its six pixel
  programs add the colour sum ("specular add 1"), without
  `GL_EXT_secondary_color` none. The aircraft looks alike, its brightest
  1 % of pixels 168/189/181 against 167/189/182: this view has no
  highlight the sum would show.
- **FlightGear, runway lights (point parameters).** At dusk the runway
  lights look as at 1.3.0 by eye (its attenuation keeps them about 3
  pixels at these distances). With `--timeofday=midnight` the lights are
  round dots of about three pixels, as without the point-parameter rows
  (below the horizon 21 and 19 dots of 20 to 27 capture pixels each).

### The GL 1.4 tech demos

**State: six of the nine show their 1.4 feature at GL 1.4.0, Humus'
StencilShadows runs bump-mapped and shadowed on combine4, two do not
start for runtime DLLs the machine lacks** (`C:\GL14DEMO`, the reference VM, card B, 2026-11-25 and
2026-11-27). Each windowed unless marked.

| Demo | The 1.4 feature | At GL 1.3.0 | At GL 1.4.0 |
| --- | --- | --- | --- |
| Delphi3D TestExt | `GL_EXT_point_parameters` (required) | stops: "Your OpenGL implementation does not support GL_EXT_point_parameters!" | runs: red points whose size falls with their distance |
| CodeSampler Texture Addressing | `GL_MIRRORED_REPEAT_ARB` (not checked) | runs. F1/F2 step through the wrap modes. Mirrored repeat gives `glTexParameteri: GL error 500 (GL_INVALID_ENUM) for 2802, 8370` and the quad keeps the mode before it. Border clamp draws | `GL_MIRRORED_REPEAT_ARB` on s draws the "5" mirrored every other copy, no GL error |
| Paul's Projects, shadow-map tutorial | `GL_ARB_depth_texture`, `GL_ARB_shadow` (required) | stops: "I require ARB_depth_texture and ARB_shadow extensions" on its console. Its GLee asks for the 1.2 imaging entries (NULL) and every 1.3 core and `ARB` entry | runs: the torus and the spheres cast their shadows on the floor and the torus on itself, 661 fps (512 x 512 window) |
| Paul's Projects, shadow-map demo | `GL_SGIX_depth_texture`, `GL_SGIX_shadow`, `GL_EXT_blend_minmax` (its hardware path) | runs its 8-bit path (multitexture and combine). `Error Log.txt`: "Hardware Shadow Mapping (SGIX_depth_texture and SGIX_shadow) Unsupported or EXT_blend_minmax unsupported" | `Error Log.txt`: "SGIX_depth_texture supported!", "SGIX_shadow supported!", "EXT_blend_minmax supported!", "Hardware Shadow Mapping Supported". The hardware path and the 8-bit path below |
| Delphi3D shadowmap | `GL_ARB_depth_texture`, `GL_ARB_shadow` (required) | stops: "This demo requires GL_ARB_depth_texture!", one `glCopyTexSubImage2D` GL_INVALID_OPERATION before, from its paint before its setup | runs: the teapot and the torus cast their shadows in the spotlight, 158 fps, no GL error |
| Delphi3D stencil shadows | `GL_EXT_stencil_wrap` (its "Stencil wrapping" box, ticked only when the name is there), crossbar or `GL_NV_texture_env_combine4` | runs at 60 fps on combine4 with the box unticked | "Stencil wrapping" ticked, shadow volumes drawn, 260 fps |
| Humus StencilShadows (full screen) | crossbar or `GL_NV_texture_env_combine4` | runs at 60 fps on combine4, bump-mapped and shadowed. Its framework names `GL_EXT_stencil_wrap`, the blend names and `GL_SGIS_generate_mipmap` too | bump-mapped and shadowed, 285 fps |
| NVIDIA SDK 9.5 infinite_shadow_volumes | `GL_SGIS_generate_mipmap` (not checked) | does not start: `MSVCP71.DLL` and `MSVCR71.DLL` are not on the machine | not run again (the DLLs are missing in the VM). On the test PC, with Max Payne 2's copies beside it, it draws its shadowed figure (2026-12-05) |
| Humus Volumetric Fogging (2004 build) | `GL_EXT_blend_subtract` | does not start: `OpenAL32.dll` and `vorbisfile.dll` are not in its zip. With others' copies beside it it faults in KERNEL32 before any GL call | not run again (the DLLs are missing) |

Delphi3D stencil shadows' `glLightf(GL_LIGHT0, GL_SHININESS, 0)` gives
GL_INVALID_ENUM at every level (`Renderer.pas`: a material parameter
given to a light).

#### Paul's Projects' shadow-map demo

Key 3 (24-bit hardware shadow mapping) draws the shadows at 570 fps, 559
at a 512 map. Its default 8-bit path draws them at 384 to 387 fps, 213
at a 512 map (553 on key 3 in the same run, the tab's vsync off with
`nvset vsync off`, at the application's vsync both paths 60,
2026-11-30).

**The 8-bit path.** Each frame the demo draws the scene's depth from the
light into a 256 x 256 corner of the window (colour writes off), reads
it back with `glReadPixels(GL_DEPTH_COMPONENT, GL_UNSIGNED_BYTE)` into
its own memory and gives it to a `GL_ALPHA8` texture with
`glTexSubImage2D` (its `Main.cpp`, `RenderFrame`). The compare is the
combiners' and the alpha test's. Before the ICD had its read-back buffer
(`gl/design.md` section 3) the CPU read the depths from the VRAM staging
buffer through BAR1, two bus reads a pixel ([hw/card.md](hw/card.md)
"MMIO quirks"): 93 % of 300 CPU samples of the running demo fell in
`zs_rows`, that loop (`tools/vm/eipsample.py`, 12 s), and the demo drew
9 frames a second (8.57 at the application's vsync, 9.03 with it off).
Through system memory it draws 384 to 387 frames a second (the step's
own timings before and after: `gl/design.md` section 11). Its CPU time
is mostly its own immediate-mode and display-list drawing (`zs_rows`
and the depth packing 17 % of the samples). The reference VM, card B,
the same boot, the two `nv50gl.dll` builds swapped back to back on a
quiet host (load average about 1), 2026-11-30.

## DOS games

### Duke Nukem 3D in a full-screen DOS box

**State: runs on the test PC on both screens with no wrong pictures, 82
% of its frames come one frame after the one before** (the test PC,
2026-11-18 and 2026-11-19). Duke Nukem 3D Atomic (the Build engine under
DOS/4GW), `ScreenMode = 1` (VESA 2.0), 800x600, started from Windows 98
on the test PC with the driver's desktop at 1024x768x32 and the second
screen on. Its DOS setup also runs in a DOS box from E: in the reference
VM (2026-11-07). The DOS box is the VBIOS's: the driver has released the
display, and what runs of it is the fan tick (`docs/hw/display.md`
"Release and DOS boxes" has the measurements behind every line here).

- **Its PIF sets a fixed DPMI memory size**: with the DOS box's "DPMI
  memory" left at "Auto" on a PC with a lot of RAM (4 GB on the test PC,
  2026-11-15) DOS/4GW stops with "DOS/16M error: [6] not enough memory
  to load program". A fixed size in the program's properties (Memory >
  DPMI memory: 16384 or 32768 KB is plenty, and the test PC's PIF has
  65535) lets it start. This holds for every DOS/4GW and DOS/16M program
  in a Windows 98 DOS box, not only this game.
- **What it does**: VBE mode 800x600x8 with a linear framebuffer, a ring
  of at least seven pages (the display start walks through multiples of
  480000 bytes: CR35 0, 1, 3, 5, 7, 9, 10 seen with `regpeek`), its game
  clock from the PIT at 120 Hz. With `DNRATE` its counter reads 59 and 60
  standing on the first level's roof: one flip a frame of the DOS box's
  59.8 Hz raster.
- **How it flips** (the test PC, 2026-11-19, the trap's log): through
  VBE 2.0's protected-mode interface, eight CRTC writes a flip, 43 to 52
  flips a second, no INT 10h 4F07h at all. Every start is one of the
  seven pages'. It does not wait for the retrace bit before the write:
  its starts are spread over the raster, most in the picture's lower
  half. It reads port 3DAh 82000 times a second all the same.
- **The picture is 800x600 scaled into a 640x480 raster.** Left to
  itself the VBIOS shows it on both screens when port 2 is the primary
  and on the first only when port 1 is. The driver puts the second
  screen's output on head 0 before the VBIOS's mode set (`DosSecond`,
  `docs/hw/display.md` "Release and DOS boxes"): the game then shows on
  both screens with either port the primary (the test PC, 2026-11-19).
- **"A single frame half drawn" (the status bar in the middle of the
  screen)**: one frame shown from a wrong display start. The VBIOS
  writes the start as three byte registers and the display takes them at
  its blank whether or not the third is written. The wrap from the ring's
  last page to its first is the worst case (a start 276 lines into
  another page puts that page's status bar at the middle). Reproduced
  with `VBEPACE`'s unsynchronised flips (10 of 300 captured frames), and
  with flips that wait for the retrace none in 196 s. How the game,
  which flips once a frame, comes to write the start at the display's
  blank is not known (a watch on its status bar over five minutes of the
  demo loop is not selective enough: every red flash trips it). The
  driver traps the CRTC ports of a DOS program in a VBE mode and writes
  the three registers as one, through the CRTC's mirror in two stores
  (`DosFlip`, `docs/hw/display.md`). With it the test PC shows no wrong
  pictures (judged by eye, 2026-11-19). Two earlier forms failed there:
  six port writes guarded at a fixed line let a whole wrong picture
  through now and then (the guard line is measured only for unscaled
  rasters), and a first build switched the protection off for the
  session after one time-out (the VM lost the CPU between two of the
  writes while the game loaded: 67 of some 24000 starts written as one).
  Plain DOS on the same card is expected to show the wrong frames (not
  measured).
- **Why it misses frames**: the VBE modes' linear framebuffer is
  uncached (BAR3's upper half, not the BAR1 the driver makes
  write-combining, `docs/hw/display.md` "Release and DOS boxes"): 40 ns
  a byte in the VM, which for 480000 pixels is the whole frame. Uncached,
  of 20806 starts 13227 came one frame after the one before and 5946 two
  (8 minutes of play, 2026-11-19). The driver makes it write-combining
  (`LfbWC`: MTRR.VXD, which refuses on the test PC, then PAT): writes
  along a row 1 ns a byte (an 800x600 page in 500 us), down a column 96
  ns a byte (46 ms a page), and the game shows 82 % of its frames one
  frame after the one before and 14 % two (65 % and 28 % uncached, the
  test PC, VBEPACE `vm` and the trap's log, 2026-11-19). The engine
  draws walls and sprites in columns, which stay the limit.
- **The sound's delay** seen in one run went with a setting of the sound
  emulation, not the driver's (2026-11-19).
- **The longer retrace bit** (`DosRetrace`): a trap of port 3DAh cost
  this game its sound's timing (200 ms behind, by ear) for a little
  smoother pace. The bit is made longer in the card instead (CR11: 399
  us against 105 us), with no trap.
- **"Wobbly" pacing**: not the driver holding the game up. A DOS program
  in the full-screen box loses the CPU for at most 0.25 ms at a time
  (1.7 % in all) and every tick of a 120 Hz timer arrives on time (5
  minutes, 28807 ticks). What is uneven is the flip: a wait for the
  retrace misses the 105 us pulse about once in 500 frames under Windows
  and shows a frame twice (every 8 to 10 s at 60 frames a second), the
  BIOS call that waits itself (4F07h BL=80h) takes two frames every time
  where the protected-mode interface takes one, and the raster's 59.8 Hz
  walks against the game's 120 Hz clock. Which of them the eye sees as
  "slower, then faster" is not settled, and plain DOS is not compared
  (`VBEPACE 20 vtpn` in both, [open-points.md](open-points.md)).

### Doom and Doom II in a full-screen DOS box

**State: both run in a full-screen Windows 98 DOS box, no defects seen**
(played by hand on the test PC, 2026-11). Doom and Doom II are played at
length in a full-screen DOS box on the test PC and judged by eye.
Nothing is measured (no pacing figures, no frame captures), and the
versions and sound settings are not recorded. The DOS box is the
VBIOS's, as for [Duke Nukem 3D](#duke-nukem-3d-in-a-full-screen-dos-box).
The other DOS games of the test PC's Start menu:
[The bare-metal runs](#the-bare-metal-runs-on-the-test-pc).

### Comanche 3

**State: works, played by hand several times on the test PC**
(2026-12-08). Comanche 3 is a DOS game, its files in the games disk's
`Dos/` folder and on the test PC in `C:\GAMES\C3`. Its version, how it
was started, its video mode and its settings are not recorded, and
nothing is measured.

## SDK samples and test suites

The sample-by-sample tables are [tests/sdk/README.md](../tests/sdk/README.md).
What the samples taught is here.

### DirectX 7.0a SDK: DirectDraw samples

**State: all run** (2026-11-02). Binaries from Microsoft's DirectX 7.0a
SDK (archive.org item dx7adxf, `dx7adxf.exe` md5
e55086ddcef274fbfe47fc3199ae4386, `DXF/samples/multimedia/ddraw/bin`),
on a CD image.

- **DDEx1-DDEx5**: 8-bit flips, GDI text into the back buffer through
  GetDC, DDEx2's bitmap, BltFast from offscreen surfaces, colour-keyed
  sprites, palette animation: right. DDEx1 showed noise after its first
  flip at 640x480x8 until the CRTC start writes stopped clobbering a
  neighbouring register (ours).
- **Donuts** (DX7's SpaceDonuts), 640x480x32: splash and play right,
  59.8 flips a second by the host's clock. Its own frame counter shows 62
  at 60 Hz because the guest's clock runs slow under its load. It exposed
  the flip take point: with completion timed to exactly the take, 2 % of
  its flips counted done early (61.2 a second at 59.96 Hz). With a frame
  of margin 600 flips in 10.04 s, all seen taken.
- **Stretch** (windowed, 1x1, 3x3, 3x1 through a clipper), **Wormhole**
  (8-bit palette animation), **FSWindow** (16-bit flip chain with a GDI
  dialog over it): right.
- **ModeTest** lists 640x480 to 1600x1200 at 8/16/32 (VBE path).
- **DDOverlay** says the adapter has no overlays (none advertised).
  **Mosquito**, the other overlay sample, was not run (overlays:
  [open-points.md](open-points.md)).
- The samples exposed stale VxD handles: the next DDEx process with a
  reused process id got the previous one's closed handle (runtime.md
  §2).

### DirectX 7.0a SDK: Direct3D samples and tutorials

**State: all 27 samples and the 5 tutorials run** (2026-11-03).
`DXF/samples/multimedia/d3dim/bin`, the tutorials built from
`src/tutorials` with MinGW. On the T&L HAL device unless noted. Full
screen is the samples' Alt-Enter at 640x480x16, windowed the 1024x768x32
desktop. (The DX7 SDK has five tutorials, not six.)

- **Boids**: windowed and unthrottled it made 188,735 DrawPrimitives2
  calls and 10.8 million draw tokens in about 20 s. Full screen
  flip-paced at 59.76 fps with the runtime's software T&L on the plain
  HAL device, the globe textured. Two Boids side by side draw since the
  msvcrt fix (contexts 1 and 2, the second at 1129 fps windowed). A
  second Boids hung Windows before (runtime.md §10). Boids next to
  Notepad was always fine.
- **Billboard**: windowed, then full screen at 640x480x16 through
  Alt+Enter: 2,198 flip-paced DrawPrimitives2 calls in about 20 s, a
  SETRENDERTARGET every frame, alpha-tested trees, clouds, shadows at
  59.76 fps.
- **MTexture**: single-pass multitexture at 59.76 fps.
- **BumpEarth**: right windowed. A managed V8U8 bump map first made
  DrawPrimitive fail with `E_NOTIMPL` (DirectDraw's emulation cannot
  blit bump formats, fixed with DDCAPS_CANBLTSYSMEM). **Program bug, not
  ours**: any device rebuild (Alt-Enter, or maximising the window at 32
  bpp) runs InitDeviceObjects again, which takes `GetMenuState(IDM_U8V8)
  == MF_ENABLED` to mean V8U8 is there. By then the item is checked
  (`MF_CHECKED`), and the other two formats it accepts are L6V5U5 and a
  24-bit U8V8L8 nobody has: "Generic application error" while V8U8 was
  the only bump format offered. With L6V5U5 offered (2026-11-10) the
  rebuild takes it: Alt-Enter from the window gives the bump-mapped
  Earth at 640x480x16 with an L6V5U5 bump map (the HAL's texture line),
  Alt-Enter back gives it in the window again on V8U8 (its Options menu:
  U8V8 checked, U5V5L6 offered, U6V8L8 grey), no error (the reference
  VM, card B, capture, 2026-12-03).
- **BumpWaves**: white water until the managed bump map worked. While
  the runtime could not load the map it announced the handle again with
  CreateSurfaceEx every frame (278 times in one run).
- **EnvCube**: right windowed. Full screen it was almost white on the
  monitor: one flip buffer got every frame and the other stayed white,
  because the back buffer (handle 2) was not registered and flips move
  handles with memory. Right since the handle fixes (59.76 fps). It asks
  `D3DRENDERSTATE_ANTIALIAS` SORTINDEPENDENT on its cube faces, which is
  ignored (not advertised).
- **ClipMirror**: the reflection was not clipped until user clip planes
  (2026-11-03), right since.
- **MFCTex**: "Device validated OK", draws. Each of the 15 preset
  texture-stage effects of its combo box (Modulate to Detail Add)
  validates and draws what its stages say with env2.bmp, spotlite.bmp
  and the blue diffuse colour: the walls blue for Modulate, brighter for
  Add, the plain wall for Decal Alpha and Single Channel Light Map (the
  BMPs carry no alpha), the spotlight alone for the two linear blends
  (texture and diffuse alpha 1), spots added for Modulate and Late Add
  and Add with smooth saturation, inverted for Multitexture Subtract (the
  reference VM, card B, GDI screenshots, 2026-12-03). The DX8.1 SDK's
  MFCTex has the same 15 presets and draws the same pictures. Started
  while MFCFog was open, the DX7 MFCTex hung Windows before the msvcrt
  fix (as did EnvCube next to the Enumerate tutorial).
- **Compress** (DXT1), **Bend**, **Dolphin**, **Filter**, **Fireworks**,
  **Flare**, **Lightmap**, **Lights**, **MFCFog**, **Mipmap**,
  **ShadowVol**, **ShadowVol2**, **SphereMap**, **StencilDepth**,
  **StencilMirror**, **VBuffer**, **VideoTex**, **WBuffer**, **XFile**
  (tiger.x): right.
- **Tutorial Enumerate**: lists RGB Emulation, Direct3D HAL and Direct3D
  T&L HAL, and on the HAL device it is right (lit cones). **Program bug,
  not ours**: the T&L HAL choice exits at once, because the tutorial puts
  the Z buffer in video memory only for `IID_IDirect3DHALDevice`
  (winmain.cpp:424) and a hardware device does not take a system-memory
  Z buffer.
- **Tutorials Triangle, DrawPrims, ZBuffer, Texture**: right windowed.
- **Judging**: photos, and for EnvCube both flip buffers read out of the
  guest. Golden images against Windows XP with NVIDIA's driver
  (tests/sdk/README.md) were never taken. The DX7 reference rasterizer
  is not installed (runtime.md §7).

### DirectX 8.1 SDK: Direct3D samples

**State: all run, every one on the HAL but VolumeTexture and RTPatch,
which offer the reference rasterizer** (features not advertised,
2026-11-07 to 2026-12-03). There are 34 samples. The gate log's "36"
(2026-11-07: "35 of 36 on the HAL") counts the files of the SDK's `bin`
directory, which also holds `DxTex.exe` (the texture tool) and
`Moire.scr` (a screen saver), run once on 2026-12-03 (listing of the
unpacked SDK, 2026-11-20, tests/sdk/README.md). Binaries from
archive.org's `dx81sdk_full.exe` (md5 28533018267fa278bb1c603a67d86d2f,
`DXSDK/samples/Multimedia/Direct3D/bin`), media through the `DX81SDK
Samples Path` registry value, the samples' default windowed 400x300x32
device. Judged by screen dumps through BAR1 (2026-11-07, not in the
repository).

- **PointSprites** on "HAL (hw vp)" (2026-11-15, the VM, windowed
  400x300x32 D16): 422 fps, the sparks drawn as textured point sprites
  with their reflection, no FAULT and no [E] line. Hardware vertex
  processing with point sizes was the last unrun part of the
  point-sprite caps (MaxPointSize 64).
- **CD3DFont** (in every sample) records a state block, captures it and
  applies two per text draw. With state blocks ignored its alpha test
  and blending stayed set: BumpUnderWater, OptimizedMesh, ShadowVolume
  and Water went black or lost their mesh (meshes lit with material
  alpha 0 vanished). OptimizedMesh sends 116446 STATESETs in one
  context.
- **BumpWaves**: undivided water stripes until
  `D3DPTEXTURECAPS_PROJECTED` was advertised (the runtime rewrote COUNT3
  | PROJECTED to COUNT2, found by running the sample's state through the
  shader compiler and its simulator on Linux, then confirmed in the HAL
  log).
- **CubeMap**: its teapot uses FVF 0x112 (32 bytes) over a 24-byte
  vertex buffer, refused until short strides were accepted (legal in
  DX8).
- **EnhancedMesh**: draws the mesh. N-patches are not advertised, so no
  tessellation.
- **Cull** draws the scene into the two halves of its target, each with
  its own viewport and Clear. Its left (debug) view stayed uncleared and
  its right view showed stale memory until a Clear was bounded by its own
  viewport instead of the last draw's (hal32/design.md 16, "Clears",
  ours, fixed 2026-12-03). The left view shows the frustum's translucent
  planes and teapots in red and green, the right view only green ones,
  as its readme says, and N snaps the left camera to the right one (the
  reference VM, card B, capture, 2026-12-03).
- **PointSprites, SphereMap, VertexBlend, SkinnedMesh**: right through
  the runtime's vertex processing (SkinnedMesh chooses mixed).
- **BumpSelfShadow, MFCPixelShader**: on the HAL with pixel shaders
  offered (2026-11-07, BumpSelfShadow's Earth bump-mapped).
  MFCPixelShader's six shaders each compile ("Success") and draw what
  their instructions say on its turning square: the diffuse gradient
  (0), the DirectX logo (1), the logo modulated by the gradient (2), a
  blend of the logo and the second texture by the gradient (3), the logo
  scaled by the gradient plus the second texture (4), and the sum of both
  textures and both colours, saturated near white (5) (the reference VM,
  card B, GDI screenshots, 2026-12-03). Its Change Device offers REF,
  which renders nothing here (below), so no reference picture.
  **VertexShader, DolphinVS**: hardware vertex processing with vertex
  shaders offered (2026-11-07), right.
- **VolumeFog**: fell back to the reference rasterizer ("Device does not
  support this Usage/ResType") until A8R8G8B8 became a render-target
  format. It draws a white fog volume among green pillars on the HAL, the
  floor in grey bands, 445 fps windowed (2026-12-03), not judged against
  a reference: the guest's runtime has only the reduced reference device,
  which renders nothing ("Warning: Nothing will be rendered", the sample
  framework's message when REF is chosen), and no Windows XP picture was
  taken ([open-points.md](open-points.md)).
- **BumpEarth** (DX8.1): Alt-Enter to 640x480x16 and back, bump-mapped
  both ways (2026-12-03).
- **VolumeTexture**: volume textures not advertised. **RTPatch**:
  patches not advertised. Both offer the reference rasterizer.
- Right in every run: BillBoard, BumpEarth, BumpLens, ClipMirror,
  DotProduct3, Emboss, FishEye, Lighting, MFCFog, MFCTex, Pick,
  ProgressiveMesh, StencilDepth (D24S8), StencilMirror, Text3D.

### DirectX 9 SDK samples

**State: not run.** With Direct3D ending at DX8.1 they matter only as
DX9 applications on the DX8-level device (runtime.md §8).

### Wine's test suites

**State: not run on Windows 98 as suites, cases ported.** The way to
run them, if wanted: cross-compile Wine's ddraw and d3d8 tests with
MinGW, `-DUNICODE` off, stub the APIs Win98 lacks, and if that is not
enough run them under KernelEx in a second, clearly labelled VM image,
never in the driver-test image (KernelEx patches system DLLs,
docs/environment.md 5.21).

Their value is Windows' recorded behaviour. Cases ported into
d3dtest/d3d8test or used as the semantics' source (runtime.md §6-7):
ddraw7 `test_table_fog_zw` and `test_fog_special`, d3d8 `device.c`
`test_multiply_transform`, d3d8 `visual.c` `fog_with_shader_test` and
`cnd_test`, d3d9 `visual.c` `constant_clamp_ps_test`, `texbem_test`,
`texkill_test`, `texdepth_test`, `test_signed_formats` (L6V5U5), d3d8
`test_specular_shaders`, `test_specular_lighting` and `test_fog`
(shader/frontend/design.md).

## Topics across titles

### OpenGL in the games directory

**State: every program read on the host, the OpenGL games run (their
sections).** What every program in the reference setup's games directory
(`$GAMES_SRC`, the source of the VM's games disk,
[reference-setup.md](reference-setup.md)) asks of an OpenGL driver, read
from its files on 2026-11-15 with `python3 -I tools/linux/glstrings.py
--aggregate --archives $GAMES_SRC/*` (read-only, [testing.md](testing.md)
4.2, the tool's header documents its filter). The full output is not in
the repository. The tool reproduces it in one to two minutes. What each
game asks for in detail is in its section.

**What strings settle and what they do not.** A name in a file is a name
the program binds or looks for, not one it calls: Wolfenstein's engine
(Quake III's) and Unreal's OpenGLDrv bind all 336 GL 1.1 entries by name
and call a subset, so the entry-point lists are upper bounds. The calls
would come from an in-guest census (`GlCensus`), which is not built.
Extension names are what a binary looks for. Its own messages say what
it does without them.

**Unpacking.** The UT2003 demo's installer is a WinZip self-extractor:
its members are read in memory (the System files were also copied into
the host for reading). The Wolfenstein ISO's `Setup\Setup.exe` (661 MB)
is a Wise installer whose payload is 175 raw deflate streams, each
followed by its CRC32. A one-off script inflated them on the host (all
CRCs right) without running anything: all 15 PE files of the installed
directory are byte for byte (SHA-256) files of the installer.

| Program in `$GAMES_SRC` | OpenGL | Renderer file | Built (PE link date, UTC), version |
| --- | --- | --- | --- |
| Quake 2 | the renderer `ref_gl.dll` (or `ref_soft.dll`) | `ref_gl.dll` | the retail CD's `Install/Data` (track 1 of the CD image), unpatched |
| Quake III Arena | the only renderer | `quake3.exe` (renderer linked in) | 1999-11-24, "Q3 1.11": the retail CD's `Quake3/` folder, unpatched. The CD also carries the point releases 1.16n to 1.32 in `Patches/` |
| Return to Castle Wolfenstein | the only renderer | `WolfSP.exe`, `WolfMP.exe` (renderer linked in) | 2001-11-13, "Wolf 1.0.0" (single player), "Wolf 1.0" (multiplayer): the retail CD, unpatched |
| Unreal Tournament | a renderer to choose (the `.ini` has `GameRenderDevice=D3DDrv.D3DRenderDevice`) | `System/OpenGlDrv.dll` | 2002-09-07, "OpenGL renderer built: VOGEL FIXME". The engine is 436 (`UNREALTOURNAMENT.log`: compiled 2000-10-24) |
| Unreal Tournament 2003 demo 2206 | a renderer to choose (`RenderDevice=D3DDrv.D3DRenderDevice`, the OpenGL line commented out in `Default.ini`) | `System/OpenGLDrv.dll` in the installer | 2003-02-17, the build of the demo's other DLLs |
| Deus Ex 1.112fm | a renderer to choose (`DeusEx.ini`: D3DDrv) | `System/OpenGlDrv.dll` | 2000-12-21. The engine is 1100, compiled 2001-01-29 (`DEUSEX.log`) |
| Max Payne 1.05, Max Payne 2 1.01 | **none**: no OpenGL import, name or module in their 15 and 33 PE files | `e2driver/e2_d3d8_driver_mfc.dll` (d3d8.dll. Max Payne 2's executable and `SysInfo.dll` also name d3d9.dll) | - |
| Motorhead, Sega Bass Fishing, Neverhood, the AquaNox demo installer (a UPX-packed download stub), the two PE files in `Dos/` (Comanche 3's `MAKEICON.EXE`, a Doom patch), Motorhead's patch in `ISO/` | none | DirectDraw and Direct3D. Motorhead also Glide (`glide2x.dll`) and PowerVR SGL (`sgl.dll`) | - |

**Not in the directory** (the other titles of the OpenGL gates,
[design.md](design.md) "Phases and gates"): Jedi Knight II, Star Trek:
Elite Force, Medal of Honor: Allied Assault, Soldier of Fortune II,
American McGee's Alice, Serious Sam: The First Encounter and The Second
Encounter, Unreal, and the full Unreal Tournament 2003 (only the demo is
here). Their freely distributed demos are installed on the VM's C:
([OpenGL demos and test programs](#opengl-demos-and-test-programs)), and
gates 8.6 and 8.8 passed on them ([gates.md](gates.md)).

### Against the OpenGL plan's section 5

What the files show against what the OpenGL plan
([history/plans/opengl-plan.md](history/plans/opengl-plan.md)) section
5 expected of the games:

| Plan claim | The binaries |
| --- | --- |
| 2.2: Wolfenstein loads `opengl32` by `r_glDriver` with Quake III's code, GDI's pixel-format functions, generic formats refused | **confirmed** (the strings, the gdi32 imports, `r_allowSoftwareGL`, `r_maskMinidriver`). **New**: the Glide check and the WickedGL drivers in `gl/` before it |
| 5.1: Wolfenstein's extension functions (multitexture, CVA, `PNTrianglesiATI`), `wglSwapIntervalEXT`, the 3dfx gamma pair | **confirmed**. `glPNTrianglesfATI` is bound too |
| 5.2: Wolfenstein looks for `GL_EXT_texture_compression_s3tc` or `GL_S3_s3tc` | **contradicted** for 1.0: the EXT name only |
| 5.2: `GL_NV_fog_distance` (Wolfenstein), `GL_EXT_texture_filter_anisotropic` and `GL_ATI_pn_triangles` (single player) | anisotropy and PN triangles **confirmed** as single player only. Fog distance is **single player only** too in 1.0 |
| 5.3: which OpenGLDrv the installed Unreal Tournament holds | **settled**: the later (Vogel) renderer, not 432's. The 432 list does not apply. The later file **confirms** and **adds** what the row below the table lists |
| 5.3: Unreal Tournament 2003's OpenGL renderer: vertex arrays with a vendor buffer extension, lighting, coordinate generation, texture matrices, multitexture with combine (possibly dot3), cube maps, fog, stencil, precompressed S3TC, whether it runs without S3TC and needs a program extension unknown | for the demo **confirmed**: NV and ATI (and Apple) vertex buffers, all optional, lighting, coordinate generation, projectors, fog and cube maps (`GL_ARB_texture_cube_map`) by its method names, `GL_ARB_texture_env_combine`, precompressed S3TC, **optional** (a warning). **Not named** and **new**: the rows below the table |

- **5.3, Unreal Tournament's renderer in detail.** The 432 list
  (`GL_S3_s3tc`, `WGL_EXT_swap_control`, `GL_WIN_swap_hint`,
  `GL_SGIS_multitexture`, `GL_EXT_clip_volume_hint`, point parameters,
  `SGI_cull_vertex`) does not apply. Of the later file's upper bound it
  **confirms** `GL_EXT_texture_env_combine`, `GL_EXT_secondary_color`,
  `GL_EXT_texture_lod_bias` and precompressed S3TC
  (`glCompressedTexImage2DARB`), and **adds** `GL_ARB_texture_env_combine`,
  `GL_NV_texture_env_combine4`, `GL_SGIS_texture_lod`, anisotropy,
  `GL_EXT_bgra`, paletted textures. The upper bound's vertex programs,
  `GL_ATI_texture_env_combine3` and `GL_EXT_multi_draw_arrays` are
  **not** in it.
- **5.3, the UT2003 demo's renderer in detail.** **Not named**: any
  program extension, `GL_ARB_vertex_buffer_object`, dot3, the EXT
  combine name. **New**: `GL_EXT_bgra` required, with
  `glDrawRangeElements` in its group, `GL_ARB_texture_env_crossbar` and
  the NV/ATI combine3/4 extensions looked for.

### What the programs ask of the GL version

**No program reads the version number or asks for a GL 1.3 core
entry.** Read with `python3 -I tools/linux/glstrings.py --aggregate
[--archives]` over `$GAMES_SRC`'s Quake 2, Quake III Arena, Wolfenstein,
Unreal Tournament, the UT2003 demo's installer and Deus Ex, and over the
demos' executables and renderers copied out of the VM: both Serious
Sams' `Engine.dll`, `jk2sp.exe`, `stvoy.exe`, `stvoyHM.exe`, `SoF2.exe`,
`MOHAADemo.exe`, `alice.exe`, `glquake.exe`, Half-Life's `hw.dll` and
`hldemo.exe`, Quake III 1.32's `quake3.exe`, and the 48 NeHe lessons,
with a scan of their ASCII and UTF-16 strings for version numbers
(2026-11-22) and for the 1.3 core names, exact, ASCII and UTF-16
(`glActiveTexture`, `glClientActiveTexture`, `glMultiTexCoord*`,
`glCompressedTex*`, `glGetCompressedTexImage`, `glSampleCoverage`,
`glLoadTransposeMatrix*`, `glMultTransposeMatrix*`, their `ARB` forms,
"1.3" and the 1.3 extension names, 2026-11-23). The runs at each level
confirm it ([history/opengl-runs-2026-11.md](history/opengl-runs-2026-11.md)).

- **No version comparison.** The games' renderers print the string
  (`GL_VERSION: %s`). Alice and Medal of Honor also stop on a NULL one
  ("OPENGL Version string is NULL"). No "1.2" or "1.3", no number parsed
  next to the GL strings.
- **GL 1.2 core names**: the Serious Engine (both demos) names
  `glDrawRangeElements`, `glTexImage3D`, `glTexSubImage3D` and
  `glCopyTexSubImage3D` beside their `EXT` names, in its table of
  function names (with `glBlendColorEXT`, `glBlendEquationEXT`,
  `glColorTableEXT` and the NV entries). It asks `wglGetProcAddress` for
  none of them (six names The First Encounter, seven The Second, every
  one read with `GlLog` = 1). The UT2003 demo's renderer asks for
  `glDrawRangeElements` by that name, which `GL_EXT_draw_range_elements`
  hands out at 1.1 and the version from 1.2 on.
- **GL 1.3 core names**: only Unreal Tournament's and Deus Ex's
  `OpenGlDrv.dll` name `glCompressedTexImage2D` and
  `glCompressedTexSubImage2D`, as UTF-16 strings beside the `ARB` names
  in ASCII and `_GL_ARB_texture_compression`. Neither asks for them at
  1.3.0. Nothing names `glActiveTexture` or the other core multitexture
  names. Wolfenstein's `gl\openglv3.dll` and `openglv5.dll` name
  `glMultiTexCoord4f`: they are OpenGL implementations of their own
  (their exports), not the game.
- **`ARB` names of 1.3's features**: `glActiveTextureARB`,
  `glClientActiveTextureARB` and `glMultiTexCoord*ARB` in every Quake
  III-engine game, both Serious Sams, Unreal Tournament, Deus Ex and NeHe
  lesson 22 (`GL_ARB_multitexture`, reported).
  `glCompressedTexImage2DARB` in Medal of Honor ("...GL_ARB_texture_compression
  not found" before S3TC). `GL_ARB_multisample` and the `WGL_ARB`
  pixel-format names in Soldier of Fortune II ("not found" before the
  multisample formats) and lesson 46. `GL_ARB_texture_compression` and
  `WGL_ARB_pixel_format` in the Serious Engine, not asked for.
- **The imaging subset**: no program names `glBlendColor` or
  `glBlendEquation`. Only the Serious Engine names the `EXT` forms and
  does not ask for them.
- The Windows 98 OpenGL screen savers are not installed in the reference
  VM (only the Channel Screen Saver) and were not run.

### The `GL_EXTENSIONS` bound of the Unreal engine

**Unreal Tournament 436 and Deus Ex 1.112fm fault at start-up on a
`GL_EXTENSIONS` of 1000 to 1023 bytes: the bound is 999 bytes, and the
driver's string is 984** (43 names, [gl/design.md](../gl/design.md) 7).
With the twenty 1.4 names the string was 1015 bytes, inside the
1024-byte bound of the Quake III engine's copies (Quake III 1.11 and
1.32 print it whole, 1030 characters with "GL_EXTENSIONS: "). Unreal
Tournament 436 and Deus Ex 1.112fm faulted at start-up on it: "invalid
page fault in module KERNEL32.DLL", ESP 0x0052ffe0 and 0x0052fef0, the
same with `GlLog` off and on and at `GL_VERSION` 1.3.0 (2026-11-27).
Builds whose string a dummy last name padded to 999 and 1000 bytes (test
builds, not committed, the reference VM, card B, 2026-11-28) ran Unreal
Tournament's `DM-Turbine` botmatch to its `exit` and Deus Ex's logo at
999, and both faulted at 1000 with the same dialog. 978 and 984 bytes
ran before. The cause is in the games' launchers (`UnrealTournament.exe`
and `DeusEx.exe`, the same code in both, read with `objdump` on the
installed copies, which match the games disk's):

- `OpenGLDrv.dll` logs the string only when it is shorter than 1024
  bytes (`strlen` against 0x400, then `debugf(NAME_Init, "GL_EXTENSIONS
  : %s", appFromAnsi(...))`). Its `FindExt` looks for names in
  `appFromAnsi`'s copy, which keeps the first 1023 bytes.
- The launcher's log file device (`FOutputDeviceFile::Serialize`)
  builds each line in `TCHAR Ch[1024]` with `appSprintf(Ch, "%s: %s%s",
  "Init", line, "\r\n")`, which Core.dll implements as
  `_vsnwprintf(Ch, 1024, ...)`: a line of 1024 characters or more gets
  no terminator. The copy into `ANSICHAR ACh[1024]` right above it on
  the stack (`for (i = 0; Ch[i]; i++) ACh[i] = Ch[i] < 256 ? Ch[i] :
  0x7f;`) then runs on past `Ch`, reads its own bytes back as wide
  characters (each one 0x7f) and writes 0x7f up the stack over the
  frame's saved registers, its exception-handler record and its return
  address. The process faults in KERNEL32 after it.
- The line is "Init: " (6) + "GL_EXTENSIONS : " (16) + the string + CR
  LF (2): it fits with its terminator up to a string of 999 bytes. The
  log of a 1000-byte run holds that line cut at 1024 characters (its CR
  LF the last two) followed by 0x7f bytes. At 999 the line is whole.

A string of 1024 bytes or more is not logged and would pass, but Quake
III 1.11 keeps only 1023 ([gl/design.md](../gl/design.md) 7). With 43
names the string is 984 bytes, 15 under the bound. The IBM name
`GL_IBM_texture_mirrored_repeat` needs 31 (its name and a space). It is
the same code as `GL_ARB_texture_mirrored_repeat`, no program here asks
for it, and it stays in `caps.c`'s `pending[]`.

### S3TC in the OpenGL programs

**State: with `GL_ARB_texture_compression`,
`GL_EXT_texture_compression_s3tc` and `GL_S3_s3tc` reported, every
OpenGL program the VM has run starts and reaches play as at GL 1.3.0.
The games that ask for compression get it, their pictures show no
garbage and no holes, and no run logs a stub, a `FAULT`, an `[E]` line,
a fence timeout, an `imageSize` error or a GL error that was not there
without the rows. Quake III 1.11 and Jedi Knight II compress by default.
The UT2003 demo's warning about S3TC is gone and its fly-by runs 4.6 %
faster. Every Quake III-engine game prints the 552-byte `GL_EXTENSIONS`
whole** (the reference VM, card B, 2026-11-23). The VS step of
`docs/history/plans/s3tc-plan.md` (section 5): each program run on the
build that reports the three rows. Which game does what with S3TC, read
from the binaries and sources, is the plan's WP0 reading, summed up
below. Logs, scripts and pictures are not in the repository.

**Who compresses what** (the renderers read on the host: `objdump -d`
around `glGetString(GL_EXTENSIONS)`, the cvars' defaults, the S3TC enum
immediates, 2026-11-23):

- **The driver compresses** for every Quake III-engine game that asks:
  they pass RGBA bytes to `glTexImage2D` with an S3TC internal format
  and build their mip chains to 1x1 themselves. `GL_RGB4_S3TC` for
  images without alpha through `GL_S3_s3tc` (Quake III 1.11 and 1.32,
  Elite Force, Alice, and Wolfenstein and Jedi Knight II when only that
  name is there), `GL_COMPRESSED_RGBA_S3TC_DXT5_EXT` for every image in
  Wolfenstein through the EXT name, RGB DXT1 for opaque and DXT5 for
  alpha images in Jedi Knight II at `r_texturebits` 16, 0x83F0/0x83F3 in
  Soldier of Fortune II when its format cvars name them.
- **Precompressed data** comes only from the Unreal engines and Medal of
  Honor through `glCompressedTexImage2DARB`: RGB DXT1 in Unreal
  Tournament and Deus Ex (`UseS3TC`), RGBA DXT1, DXT3 and DXT5 on 2D
  textures and cube maps in the UT2003 demo, `.dds` files in Medal of
  Honor.
- **The generic formats** (`GL_COMPRESSED_RGB_ARB`/`_RGBA_ARB`, RGB
  DXT1 and DXT5 here) only in the Serious Engine, for textures of
  quality 3.
- **The defaults**: on in Quake III 1.11 (`r_ext_compress_textures` 1,
  the CD's configuration sets nothing), Jedi Knight II (installed 1),
  Medal of Honor (installed `r_ext_compressed_textures` 1), the UT2003
  demo (always when offered). Off in Quake III 1.32, Elite Force, Alice,
  Wolfenstein's installed configuration (its binaries' default is 1),
  Unreal Tournament and Deus Ex (`UseS3TC`), the Serious Sams (texture
  quality 1). Soldier of Fortune II's format cvars name placeholders
  ("GL_SOLID_FORMAT") that compress nothing.
- **The extension string**: Quake III 1.11 and Wolfenstein 1.0's
  multiplayer copy `GL_EXTENSIONS` into 1024 bytes, the other Quake
  III-engine games into 2048 to 8192 or keep the pointer. 552 bytes fit
  them all.

**The runs** (each started from rcagent as in
[tests/games.md](../tests/games.md), the ICD's debugcon lines and COM1
between start and end, its "context encoded N K texels into S3TC blocks
in M ms" line at the context's end, the game's console log, pictures by
GDI screenshot and the capture device, frame rates with `GlLog` off).
"Unchanged" means the same lines and errors as at GL 1.3.0:

| Program | Run | Result |
| --- | --- | --- |
| Quake III Arena 1.11 | `demo001` timedemo, 1024x768x32, from `C:\` with `+set fs_cdpath F:\Quake3` and the CD in the drive, compression by default, then `+set r_ext_compress_textures 0`, back to back | "...using GL_S3_s3tc", "compressed textures: enabled". 321.7 and 322.2 fps against 317.5 and 316.8. 2649 K texels encoded (RGB DXT1) in 383 ms, the whole run 0.35 s longer (6.97 s against 6.6 s). The demo at normal speed looks right |
| Quake III Arena 1.32 | `demo four` timedemo with `r_ext_compressed_textures` 1 and 0, back to back | "...using GL_S3_s3tc". 327.8 and 329.2 fps against 324.6 and 323.7. 2469 K texels in 320 ms. Looks right |
| Wolfenstein 1.0 (single player) | `+set r_ext_compressed_textures 1`, then 0: Esc past the intro, `spmap escape1`, the briefing, its arrow clicked, the opening in the cell | "...using GL_EXT_texture_compression_s3tc", "compressed textures: enabled". 7666 K texels into DXT5 in 800 ms. `CL_InitCGame` 1.47 s against 1.20 s (3.61 s on the first, cold load). Briefing and opening look right |
| Jedi Knight II demo | `+map demo` at the installed configuration (compression on, `r_texturebits` 16): the crawl, the opening, play | ".....using GL_EXT_texture_compression_s3tc", "compressed textures: enabled", "texture compression method: GL_EXT_texture_compression_s3tc". 12600 K texels in 1490 ms. Looks right. The two array-lock errors |
| Elite Force (single player) | `+set r_ext_compress_textures 1 +map borg1`: the briefing text, the cutscene, the level | "...using GL_S3_s3tc", enabled. 3146 K texels (RGB DXT1) in 497 ms. Looks right. The two array-lock errors |
| Elite Force Holomatch | `+map hm_borg2` at its installed configuration (compression off) | unchanged, no GL error this run |
| Alice demo | `+set r_ext_compress_textures 1 +map d_gvillage`: the first level | "...using GL_S3_s3tc", enabled. 2278 K texels in 361 ms. Looks right |
| Soldier of Fortune II demo | `+map demo_col3` at the installed configuration, then with `+set r_tf_solid_compressed GL_COMPRESSED_RGB_DXT1 +set r_tf_alpha_compressed GL_COMPRESSED_RGBA_DXT5` | installed: the same format lines, nothing compressed. With the cvars: "Compressed solid texture format: GL_COMPRESSED_RGB_DXT1", 24835 K texels in 3201 ms, the jungle looks right. The two array-lock errors |
| Medal of Honor demo | `+map m3l3` at the installed configuration (`r_ext_compressed_textures` 1) | "...using GL_EXT_texture_compression_s3tc", "...using GL_ARB_texture_compression", "compressed textures: enabled". `glCompressedTexImage2DARB` asked and given. The demo's `Pak0`-`Pak5` hold no `.dds` file (`unzip -l`), so nothing compressed is uploaded. The briefing looks right. `glOrtho` and the array-lock errors |
| Unreal Tournament 436, OpenGLDrv | `DM-Turbine` botmatch, 1024x768x32, `UseS3TC=True` in the copy given with `INI=` | [Unreal Tournament](#unreal-tournament-goty), "At GL 1.4.0": nothing compressed is uploaded (no DXT texture installed) |
| Deus Ex 1.112fm, OpenGLDrv | `UseS3TC=True` in the copy given with `INI=`: the logo and the intro map | [Deus Ex](#deus-ex-v1112fm): its packages are paletted |
| UT2003 demo, OpenGL | the fly-by Antalus, two runs a build, back to back with the same build without the rows | the warning "OpenGL renderer relies on DXTC/S3TC support" gone, "Device supports" names both. `glCompressedTexImage2DARB` and `glCompressedTexSubImage2DARB` asked. **213.7 and 213.7 fps against 204.3 and 204.3**. The foliage's alpha and the rocks look right |
| Serious Sam TSE demo | the intro and menu at the installed settings, then `tex_iNormalQuality` 33 in `PersistentSymbols.ini` | installed: nothing compressed, the log unchanged. At quality 33 the generic `GL_COMPRESSED_RGBA_ARB` (its `tex_bAlternateCompression` 1) becomes DXT5: 12186 K texels in 1383 ms, Palenque looks right, no GL error from its `GL_TEXTURE_COMPRESSED` queries |
| Serious Sam TFE demo | the intro and menu (compression type 0 installed) | unchanged, the one "level 0 now 1x1" line |
| GLQuake 0.97 | `timedemo demo1` in its console | 718.1 fps, unchanged |
| Half-Life: Uplink | `hldemo.exe -gl -console +map hldemo1`: the opening, `quit` in the console | unchanged, no entry asked, no GL error |
| NeHe lessons 1-48 | each windowed, a GDI screenshot after 6 s | lesson by lesson the same as at 1.3.0 |

**The encoder's cost at load** is the context's encode line: 0.3 to 0.4
s for the Quake III maps, 0.8 s for Wolfenstein's level, 1.5 s for Jedi
Knight II's, 3.2 s for Soldier of Fortune II's jungle with its format
cvars set (`gltest dxtspeed` in the VM: a 256x256 image in 9.4 ms as RGB
DXT1, 5.0 ms RGBA DXT1, 5.9 ms DXT3, 6.4 ms DXT5, against 0.13 ms
uncompressed). No load measured here doubles (the plan's T6). Quake 2
3.14 was not run with S3TC (it asks for nothing of S3TC).

### Multisample pixel formats in the OpenGL programs

**State: with the nine pixel formats with 2, 4 and 8 samples offered
(formats 4 to 12, after the plain 1 to 3) and `WGL_ARB_extensions_string`,
`WGL_EXT_extensions_string`, `WGL_ARB_pixel_format`,
`WGL_ARB_multisample` and `GL_ARB_multisample` reported, every OpenGL
program the VM has sets the pixel format it set without them, and no
program gets a format with samples it did not ask for. NeHe lesson 46
and Soldier of Fortune II with `r_ext_multisample` ask through
`wglChoosePixelFormatARB`, get a format with samples and draw
antialiased edges, windowed and full screen, at 32 and 16 bpp. Lesson
46's key turns `GL_MULTISAMPLE` off and on. A format's samples win over
the tab's forced FSAA. Frame rates equal the build's without the rows,
run back to back** (the reference VM, card B, 2026-11-23 and
2026-12-03). The MV step of `docs/history/plans/msaa-plan.md` (section
5): each program run on the build that reports the five rows and the
nine formats. Logs, scripts and pictures are not in the repository.

**Who asks for multisampling** (the plan's WP0 reading: the binaries'
strings and disassembly, NeHe 46's and the Serious Engine 1.10's
sources, 2026-11-23):

- **NeHe lesson 46** looks for `WGL_ARB_multisample` in
  `wglGetExtensionsStringARB`'s string and asks
  `wglChoosePixelFormatARB` for colour 24, alpha 8, depth 16, no stencil
  and 4 samples (then 2), one format, with a context current. It takes
  the answer unchecked. On a 16-bpp desktop no format has 24 colour bits
  and alpha, and it keeps its plain format.
- **Soldier of Fortune II** opens a window "Multisample Check" with a
  context at every start, looks for `GL_ARB_multisample` in its
  `GL_EXTENSIONS`, then for `WGL_ARB_pixel_format` and
  `WGL_ARB_multisample` in the WGL string, and asks
  `wglChoosePixelFormatARB` with no context current, for
  `r_ext_multisample` samples (the cvar, latched and archived, installed
  "0": "Checking for ARB multisample ... ignoring").
- **The Serious Engine** (both demos) multisamples only through the 3dfx
  T-buffer (`GL_3DFX_multisample`, which no driver here offers). The
  Second Encounter asks for `wglGetExtensionsStringARB` at start and gets
  it. No setting reaches the ARB formats.
- **No other program** names `wglChoosePixelFormatARB` or the
  multisample extensions. Quake 2 and the Serious Engine look for
  `WGL_EXT_swap_control` in `GL_EXTENSIONS`, which keeps it beside the
  WGL string. The Quake III-engine games ask for `wglSwapIntervalEXT` by
  address.

**What the programs see**: `OPENGL32.DLL` lists 36 formats, 12 of them
the ICD's (formats 4 to 12 describe as their plain twins: a descriptor
has no field for samples), and `ChoosePixelFormat` picks 1 and 3 as
without them (`gltest pf` at 32 and 16 bpp). The Quake III-engine games
print "...35 PFDs found" (26 without them) and select the same format.
`GL_EXTENSIONS` was 571 bytes on that build (Soldier of Fortune II
prints it whole). The WGL string is "WGL_ARB_extensions_string
WGL_ARB_multisample WGL_ARB_pixel_format WGL_EXT_extensions_string
WGL_EXT_swap_control". The ICD logs each window's format ("window 7d8:
drawable 640x480, format 1 (R5G6B5, depth 24, stencil 8)"), a format's
samples ("drawable 640x480x32: msaa 4x of its pixel format (4x asked):
colour kind 78, depth kind 62, both compressed, 15600 KB in all") and
each `wglChoosePixelFormatARB` with its request and answer.

**The runs** (each started from rcagent as in
[tests/games.md](../tests/games.md), the ICD's `DrvSetPixelFormat` lines
between start and end, the game's console log, pictures by GDI
screenshot and the capture device, frame rates with `GlLog` off, against
the same build without the rows, put in as `nv50gl.dll` in turn on a
quiet host, 2026-11-23). "Unchanged" means the same lines and errors as
with S3TC:

| Program | Run | Format set | Result |
| --- | --- | --- | --- |
| Quake III Arena 1.11 | `demo001` timedemo from `C:\` with `+set fs_cdpath F:\Quake3` and the CD in the drive, 1024x768x32, three runs a build in turn | 1 ("35 PFDs found", "PIXELFORMAT 1 selected") | **316.6, 320.9, 320.0 fps against 320.4, 321.1, 320.6** without the rows (S3TC's: 321.7, 322.2) |
| Quake III Arena 1.32 | `demo four` timedemo at the installed configuration, three runs a build in turn, then two with the tab's FSAA at 4x (`nvset fsaa 4`, put back) | 1 | **322.8, 323.4, 324.9 against 323.5, 321.3, 324.6** (S3TC's: 324.6, 323.7). At the tab's 4x the window's buffers "fsaa 4x forced by the driver's setting", 163.1 and 163.0 against 162.8 |
| Quake 2 3.14 | `+set timedemo 1 +map demo1.dm2`, 1024x768 full screen, the CD in the drive | 1 ("GL PFD: color(32-bits) Z(24-bit)") | **382.4, 383.4, 382.4, 383.2 fps against 381.5, 382.4** (1.3.0's: 382.1). Its timedemo ends in its open console: `quit` is typed without the console key |
| GLQuake 0.97 | `timedemo demo1` in its console, two runs a build | 1 (R5G6B5) | **714.8, 720.3 fps against 719.0, 715.4** (S3TC's: 718.1) |
| UT2003 demo, OpenGL | the fly-by Antalus, two runs a build in turn | 1 | **212.9, 213.2 fps against 213.6, 213.4** (S3TC's: 213.7, 213.7) |
| Wolfenstein 1.0 (single player) | Esc past the intro, `spmap escape1`, the briefing, the opening in the cell | 1 ("35 PFDs found") | looks right. `CL_InitCGame` 3.44 s (the first load of the boot, cold) |
| Jedi Knight II demo | `+map demo`: the crawl | 3 (its 16-bit mode, `GLW_ChoosePFD( 16, 16, 0 )`) | unchanged. 12600 K texels into S3TC blocks in 1520 ms |
| Elite Force (single player), Holomatch | `+map borg1`: the briefing text. `+map hm_borg2`, the arena | 1 | unchanged |
| Soldier of Fortune II demo | `+map demo_col3` at the installed configuration | 1 for the "Multisample Check" window and for the game's | "Checking for ARB multisample ... ignoring". The jungle unchanged |
| Soldier of Fortune II demo | `+set r_ext_multisample 4 +map demo_col3` (`myconfig.cfg` put back) | 1 for the check window, **7** for the game's (`wglChoosePixelFormatARB` for 4 samples, depth 24, stencil 8, no context current: "7 10") | "Checking for ARB multisample ... found!", "...using multisample pixelformat 7", "MULTISAMPLE PIXELFORMAT: color(32-bits) Z(24-bit) stencil(8-bits) samples(4)", the ICD's "msaa 4x of its pixel format" (640x480, 15600 KB). **The rifle's sight and the rails along its top have blended edges where the installed run's stair-step** (the same place, zoomed six times) |
| Medal of Honor, Alice, Half-Life: Uplink (R5G6B5), Deus Ex and Unreal Tournament 436 (OpenGLDrv, "Using pixel format 1"), the Serious Sam demos | each to its level or logo | 1 (Medal of Honor at 800x600) | unchanged (`SeriousSam.log` but for the memory figures, The Second Encounter's `wglGetExtensionsStringARB` asked and given) |
| NeHe lessons 1-48 | each windowed, a GDI screenshot after 6 s | lesson by lesson the format with S3TC (3, and 1 for 26, 27 and 29, 47 does not start) | the same stubs, errors and quits, 46 below |
| NeHe lesson 46 | windowed (N to "Start FullScreen?"), M to stop the squares turning, Space to toggle | 3 for its first window, then **9** (`wglChoosePixelFormatARB`: "9", "msaa 4x of its pixel format", 640x480) | **edges antialiased**: along the top edges of two tilted squares, 60 of 170 and 56 of 175 columns end in a partly covered pixel, after a toggle 0 of 170. Six short presses of Space gave off, on, off, off, on, on (the lesson reads the key once a frame: a press shorter than a frame does nothing, a longer one toggles every frame). The capture device's frames show the same steps |
| `gldemo ms=4` | windowed 640x480 and full screen 1024x768, 12 s each, and `ms=0` | 7 (`wglChoosePixelFormatARB` with no context current: "7 8 10 11"), 1 for `ms=0` | `GL_SAMPLE_BUFFERS` 1, `GL_SAMPLES` 4, its corner marks right every second, 0 failures. `ms=0`: format 1, `GL_SAMPLES` 0 |

The frame rates are the day's (host load average below 1, the capture
service running). Every pair is within a percent, as the rows predict: a
game that sets a plain format runs the same code as without them.

**Full screen, 16 bpp, other sample counts, the tab's FSAA** (the
reference VM, card B, 2026-12-03, the ICD's lines, the games' console
logs, GDI screenshots and captures, Soldier of Fortune II with `+set
logfile 2 +map demo_col3`, its files put back afterwards):

| Program | Run | Format set | Result |
| --- | --- | --- | --- |
| NeHe lesson 46 | full screen (Yes to "Start FullScreen?"): 640x480x32, the desktop's mode again, 640x480x32 again | 3 for its first window, **9** for the second ("msaa 4x of its pixel format", 640x480) | drawn right. The squares stopped with short presses of M: 538 of 750 edge columns end in a partly covered pixel with `GL_MULTISAMPLE` on, 0 of 756 after Space |
| NeHe lesson 46 | windowed on the 1024x768x16 desktop (`NVSET mode 1024x768x16`, put back) | 3 (R5G6B5, depth 16): both `wglChoosePixelFormatARB` calls (colour 24, alpha 8, 4 then 2 samples) answer no format | drawn right with its plain format, 0 of 994 edge columns partly covered |
| Soldier of Fortune II demo | `r_ext_multisample 4` on the 16-bpp desktop (its 640x480 full screen at 16 bpp) | 1 for the check window, **9** for the game's (asked colour 16, depth 16, 4 samples: "9 8") | "MULTISAMPLE PIXELFORMAT: color(16-bits) Z(16-bit) stencil(0-bits) samples(4)", "msaa 4x" (12600 KB). The jungle right |
| Soldier of Fortune II demo | `r_ext_multisample 2`, then `8`, 32 bpp | **4** ("msaa 2x", 8400 KB), **10** ("msaa 8x", 32400 KB) | the rifle's sight with blended edges at 2x and 8x, stair steps at 0 (zoomed six times) |
| Soldier of Fortune II demo | `r_ext_multisample 2` beside the tab's FSAA at 4x (`nvset fsaa 4`, put back) | the check window's format 1 "fsaa 4x forced by the driver's setting", the game's format 4 "msaa 2x of its pixel format" | **the format's samples win** (P-D3 of `docs/history/plans/msaa-plan.md`) |
| Soldier of Fortune II demo | `r_ext_multisample 0` beside the tab's 4x | 1, forced 4x | the same as the tab's 4x alone |

Soldier of Fortune II's frame rate with a format's samples, at the start
of `demo_col3` standing still, `cg_drawFPS 1`, `r_swapInterval 0`,
`com_maxfps 0`, its counter read three times two seconds apart: 333,
333, 333 fps at no samples, 285, 285, 266 at 2x (the same beside the
tab's 4x), 200, 222, 210 at 4x, 173, 173, 173 at 8x, 222, 210, 200 with
the tab's forced 4x on its plain format. Its counter has whole
milliseconds a frame, so the steps are coarse.

### Forced FSAA in the OpenGL games

**State: the driver tab's FSAA reaches the OpenGL games. Quake III 1.32
and the Unreal Tournament 2003 demo's OpenGL renderer run at a forced
2x, 4x and 8x with antialiased edges, the UT2003 demo's fly-by at 4x
judged right by eye** (the reference VM, card B, 2026-11-16). Native
path, full screen 1024x768x32, the driver's vsync off and no frame
limit. The level was set with `nvset fsaa N` before each run (the tab's
setting, which nv50gl.dll reads when the game makes its window) and put
back to the application's after. The host ran a capture viewer (about
45 % of a core) throughout, load average 1.5 to 2.5, runs back to back.

**What a game sees and does**: nothing. It asks for no multisampling
(none of these games asks for a pixel format with samples,
[above](#multisample-pixel-formats-in-the-opengl-programs)) and needs no
setting. The ICD logs its window's buffers once: `drawable
1024x768x32: fsaa 4x forced by the driver's setting (4x asked): colour
kind 78, depth kind 62, both compressed, 39936 KB in all` (2x 21504 KB,
8x 82944 KB). No stub called, no `FAULT`, no fence timeout and no frame
dropped in any run below, and no `[E]` line in the Quake III runs (the
script counts them, the Unreal Tournament 2003 runs' were not counted).

**Quake III Arena 1.32**, `timedemo 1, demo four` (1260 frames, the CD's
configuration put back before each run):

| Tab's FSAA | fps |
| --- | --- |
| application (1x) | 281.4, 287.3, 287.3 |
| 2x | 200.8 |
| 4x | 152.1, 152.4 |
| 8x | 110.8 |

4x keeps 53 % of the single-sampled rate (Direct3D's forced 4x keeps 44
% in 3DMark2001 SE's Lobby, 145.2 against 333.6, [FSAA](#fsaa)).
Pictures: q3dm0 at three places (`+devmap q3dm0`, `/setviewpos`,
rcagent's GDI screenshots, not in the repository, also zoomed by four):
the shotgun's and the player model's outlines and the steps' edges
stair-step at 1x and are smooth at 4x, smoother at 8x. The textures
inside the polygons are as sharp as at 1x (the resolve averages a
pixel's own samples only). The mirror, the HUD and the console look as
at 1x. The red "QUAKE III" banner over the mirror was dark in the first
4x and 8x shots: its shader flashes it (`rgbGen wave square 0 1 0 .5`: a
second on, a second off), and four shots in a row at 4x show it lit
twice.

**Unreal Tournament 2003 demo 2206**, the demo's fly-by on Antalus
(2310 frames, the installed detail settings, the renderer chosen in a
copy of the installed `UT2003.ini` given with `-ini=`), the OpenGL
renderer and, for comparison, Direct3D under the same forced level (the
HAL's flip chain, `docs/hw/3d.md`):

| Tab's FSAA | OpenGL fps | Direct3D fps |
| --- | --- | --- |
| application (1x) | 198.3, 197.4, 197.9 | 247.6, 249.3 |
| 2x | 124.4 | |
| 4x | 90.8, 90.9 | 129.0 |
| 8x | 62.5 | |

At 4x OpenGL keeps 46 % of its 1x rate, Direct3D 52 %: a frame costs
OpenGL 6.0 ms more at 4x, Direct3D 3.7 ms. Inferred, not measured
apart: the renderer calls `glFinish` every frame, so the GPU's added
time at 4x adds to the CPU's instead of overlapping it as under
Direct3D. The resolve and the copy are 1.1 ms of it (docs/hw/3d.md). The
minimum frame rate is 49 to 50 at 4x, 39 at 8x, 70 at 1x on OpenGL (44
and 59 on Direct3D). **A GDI screenshot during a run stalls the game for
about 0.68 s**: the first series took rcagent's screenshots 20 s into
each run, which fell inside the slower forced runs (minimum 1.44 to 1.50
fps on both renderers, 88.4 to 88.9 fps at 4x, 119.6 at 2x, 61.3 at 8x)
and after the end of the 1x ones. The table is the runs without them.
Pictures: GDI screenshots every 2 s at 1x and 4x (not in the repository.
The fly-by is a fixed sequence of frames, so the shots catch nearby
places, not the same frames): the cloth over the archway and the rocks'
outlines against the sky stair-step at 1x and are smooth at 4x, the
textures as at 1x.

**The games' files**: Quake III's `q3config.cfg` and `qconsole.log` put
back from copies taken before (byte for byte), `games.log` cut back to
its earlier 7378 bytes (the game appends a line block per `devmap`), the
directory listings compared (names and sizes unchanged). The Unreal
Tournament 2003 demo's `UT2003.ini` and `User.ini` were never written
(`-ini=`/`-userini=` copies, removed after). `UT2003.log`,
`Benchmark\benchmark.log` and `lowframerate.log` put back, the seventeen
new `Benchmark\Results\avgfps-*.log` copied out and removed, the
listings unchanged. The scripts, logs and pictures are not in the
repository.

### Transparency antialiasing

**State: with the GeForce page's "Transparency antialiasing" on and a
forced 4x or 8x, the alpha-tested cutouts of the Serious Sam TFE demo,
Quake III Arena 1.32 and 3DMark2001 SE's Car Chase and Advanced Pixel
Shader tests get antialiased edges. The cutouts the programs blend are
left alone, and the cost in 3DMark2001 SE's score is within the spread
between runs** (the reference VM, card B, 2026-12-01 to 2026-12-02).
What the driver does: [hal32/design.md](../hal32/design.md) section 15
and [gl/design.md](../gl/design.md) section 6. The card's masks and the
probe's cost: [hw/3d.md](hw/3d.md) "In OpenGL".

**What the programs draw** (the drivers' census lines, `taa: ...` in the
log, one for each new combination of function, reference, blending and
samples, with the switch on):

| Program | Alpha-tested draws | Taken |
| --- | --- | --- |
| Serious Sam TFE demo (OpenGL) | `GL_GEQUAL` 0.5, blending off: the palms' fronds, keyed brushes, models | yes |
| Quake III Arena 1.32, `demo four` | `GL_GEQUAL` 0.5 with blending off, and with blending that reads the source alpha | the first |
| 3DMark2001 SE, Car Chase (low and high detail) | GREATEREQUAL 128, blending off | yes |
| 3DMark2001 SE, Advanced Pixel Shader | GREATEREQUAL 107 and 128, blending off, into the back buffer (the vegetation sprites, the reeds), the same and 71, 72 and 74 into its single-sampled render targets, GREATER 0 with blending | the first |
| 3DMark2001 SE, Nature | GREATEREQUAL 127 with blending that reads the source alpha (the foliage) | no |
| UT2003 demo, OpenGL renderer, the Antalus fly-by | `GL_GREATER` 0 or 0.224, with blending | no |
| DX7 SDK Billboard | GREATEREQUAL 8, blending that reads the source alpha | no |

**What it looks like** (exact frames with `tools/vm/fbdump.py`, the same
view each run: Serious Sam's KarnakDemo at marker 3 with the world
frozen at tick 300, 3DMark2001's Advanced Pixel Shader stopped 17.0 s
after its first flip, UT2003's fly-by at frame 1200, 2026-12-01 and
2026-12-02, not in the repository). Plain alpha to coverage turns the
fronds' partly transparent texels into a see-through stipple of the 2 x
2 dither and makes the reeds fainter. With the alpha sharpened by its
derivatives the fronds and reeds stay solid and only a band about a
pixel wide at their edges takes partial coverage. At 2x the three
coverage levels dithered over 2 x 2 pixels are too coarse, so 2x is not
taken. Judged by eye on the capture pairs, the sharpened alpha looks
best in all cases, which made it the default (2026-12-02, `docs/history.md`
"Decision log" 2026-12-02).

**What it costs** (the reference VM, card B, 2026-12-02, forced FSAA
set with `nvset`, vsync off, no frame limit, runs back to back on a
quiet host, load average 0.5 to 1.2 with the VM busy). 3DMark2001 SE's
default benchmark at 1024x768x32 (`tools/vm/run3dm.sh`, two runs each,
off and on alternating):

| | 4x off | 4x on | 8x off | 8x on |
| --- | --- | --- | --- | --- |
| 3DMarks | 12466, 12450 | 12431, 12449 | 8589, 8576 | 8580, 8578 |
| Car Chase low / high (fps) | 172.9 / 104.2, 172.7 / 103.9 | 172.3 / 103.8, 172.3 / 103.8 | 116.2 / 77.2, 116.4 / 76.9 | 115.8 / 77.0, 116.1 / 76.9 |
| Nature | 63.5, 63.4 | 63.4, 63.4 | 43.6, 43.6 | 43.6, 43.6 | None |
| Advanced Pixel Shader | 175.6, 175.7 | 174.2, 174.1 | 116.9, 116.5 | 116.1, 116.1 | None |

The score moves by -0.1 % at 4x and -0.05 % at 8x, inside the spread
between runs. The Advanced Pixel Shader test loses 0.9 % and 0.5 %, Car
Chase 0.2 to 0.3 %, and every other test stays within its spread.

| Program (its own frame counter) | 4x off | 4x on | 8x off | 8x on |
| --- | --- | --- | --- | --- |
| Serious Sam's frozen view, 640x480 (as installed), two frames 3 s apart | 266, 265 | 248, 247 (-7 %) | 230, 230 | 215, 217 (-6 %) |
| the same at 1024x768 (TA5's), two rounds | 173 to 177 | 165, 166 (-6 %) | 127, 128 | 123 (-4 %) |
| Quake III 1.32, `demo four`, 1024x768 | 162.7 | 163.3 | 112.9 | 112.9 |

The sharpened alpha costs its pixel program's remap (seven instructions
with the derivatives) in every draw the decision takes, which in Serious
Sam is most of the scene. Plain alpha to coverage would cost the partial
coverage of every fragment the test discarded instead: in the probe's
worst case +58 % and +63 % against +13 % and +9 % for the sharpened
alpha ([hw/3d.md](hw/3d.md) "In OpenGL").

**With the switch off nothing changes**: `tools/vm/gates.sh` and
`gltest` keep their counts with 0 failures ([testing.md](testing.md)
section 8), and the decision answers the application's alpha test for
every draw (2026-12-02).

### OpenGL against Direct3D: where the time goes

**State: measured, and the read-back after each vertex copy is gone
(build B below)** (the reference VM, card B, 2026-11-16). 1024x768x32
unless said, the driver's vsync off, no frame limit, anisotropy and FSAA
the application's. Builds: A', the per-frame counters (with the
read-back), B, without the read-back, and experiment builds from A' (not
in the repository). The host ran a capture viewer throughout (about 45 %
of a core, the capture service's encoder about 9 %), load average 1.0 to
2.2: not a quiet host by [environment.md](environment.md) 5.19, so builds
and renderers alternate run by run on one boot and the old build runs
again at the end. Scripts and logs are not in the repository.

**What a frame holds** (the context's last lines, docs/testing.md 4.3,
divided by the glFinish calls, one a frame, K = 1024, build A'):

| Per frame | UT2003 fly-by | UT2003 botmatch | Quake III four | Unreal Tournament 436 intro | Quake 2 demo1 |
| --- | --- | --- | --- | --- | --- |
| frames (glFinish calls) | 2310 | 2310 | 1331 (1260 of the demo) | 38727 (both loops and the start) | 802 (689 of the demo) |
| array draws / glBegin draws | 256.6 / 0 | 322.3 / 0 | 117.7 / 0.3 | 274.4 / 48.9 | 0 / 1321.4 |
| vertices in the draws' ranges / immediate | 64.9 K / 0 | 97.8 K / 0 | 7.2 K / 0 | 2.4 K / 0.19 K | 0 / 7.49 K |
| KiB copied raw / converted / locked / immediate | 2292.8 / 0 / 0 / 0 | 3449.4 / 0 / 0 / 0 | 36.9 / 0 / 159.2 / 0 | 62.1 / 0 / 8.6 / 6.9 | 0 / 0 / 0 / 269.5 |
| inputs drawn from a lock's earlier copy | 0 | 0 | 26.0 | 66.2 | 0 |
| KiB of ring handed out | 2415.3 | 3589.9 | 302.0 | 322.6 | 293.0 |
| command words | 76.0 K | 116.5 K | 29.6 K | 23.2 K | 13.0 K |
| kicks (after a draw) | 17.8 (15.8) | 26.8 (24.8) | 8.5 (6.6) | 7.2 (5.2) | 4.7 (2.7) |
| glFinish's wait | 0.92 ms | 0.13 ms | 1.12 ms | 0.89 ms (a sampled run) | 0.46 ms |
| at glFinish: not kicked, kicked and not done | 2.0 K words, 6.1 batches, 25.7 K words | 2.0 K, 0.6, 2.5 K | 1.7 K, 5.3, 22.4 K | 2.0 K, 2.0, 8.2 K | 2.0 K, 0.7, 2.9 K |

The earlier line's "KiB copied at most" (8.1 MiB a fly-by frame) counted
interleaved arrays once each. The bytes really copied are a quarter of
it. Quake III and Quake 2 are drawn while the GPU is behind or level:
Quake III's GPU has three quarters of the frame's words still to do when
glFinish is called (GPU-bound in the VM at 1024x768), Quake 2's GPU has
kept up (CPU-bound).

**The fly-by at two resolutions** (three runs each, alternating):

| | 1024x768 | 640x480 |
| --- | --- | --- |
| OpenGL (A') | 196.7, 197.7, 197.7 | 250.7, 256.2, 251.7 |
| Direct3D | 249.8, 248.6, 249.7 | 302.0, 296.5, 307.0 |
| OpenGL's glFinish wait a frame | 0.92 ms | 0.04 ms |
| OpenGL at glFinish: kicked, not done | 6.1 batches, 25.7 K words | 0.1 batches, 0.5 K words |

Both renderers gain a fifth or more at 640x480: at 1024x768 the GPU (at
the VBIOS's boot clocks) limits both. OpenGL is at 79 % of Direct3D at
1024x768 (5.07 against 4.01 ms a frame) and 84 % at 640x480 (3.95
against 3.31 ms).

**Where the CPU is** (`eipsample.py` at 100 samples a second from the
ICD's 512th swap or the HAL's first "flips: 600" line, runs added up.
The fly-by lasts about 12 s, 2310 frames. Names from unstripped links of
the same builds, modules from `modlist.exe`, shares with their standard
error about 1 point):

| Where | OpenGL, A' (1600 samples, 2 runs at 193.9, 195.0 fps) | Direct3D (1800 samples, 3 runs at 246.5, 246.0, 246.8 fps) |
| --- | --- | --- |
| the driver's DLL | nv50gl.dll 62.2 % | nv50hal.dll 52.1 % |
| waiting for the GPU | `os_wait` (glFinish) 16.9 % | `pb_space` waiting for pushbuffer room 7.3 %, `chan_wait` (fences) 5.3 % |
| the vertex copy | `memcpy` 17.8 % (2.24 MiB a frame) | the SSE2 loop inlined in `prepare` 9.9 % (178 samples) |
| the read-back after each copy | 9.4 % (150 samples after one `movzbl` in `draw`) | none |
| constants (`g3d_cb_update`, `sh_nv50_build_user_cb`, `upload`, ...) | 6.5 % | 7.2 % |
| the game: engine, core, renderer, C runtime | 30.0 % (Engine 15.4, MSVCR70 6.3, Core 3.7, OpenGLDrv 3.4, KERNEL32 0.8) | 42.0 % (Engine 18.2, MSVCR70 8.9, D3DDrv 6.6, Core 4.9, D3D8 2.5, KERNEL32 0.9) |
| OPENGL32.DLL | 0.4 % | |
| ring 0 | 6.8 % | 5.2 % |

The addresses the first profile could not place (0x7c0..., 0x03c...,
0x000...) are MSVCR70.DLL (the game's C runtime), OPENGLDRV.DLL (the
game's renderer, at 0x03c90000), D3D8.DLL (loaded at 0x00470000 under
OpenGL too) and 16-bit code. OPENGL32.DLL's dispatch is 0.4 %.

**What the HAL does with the same fly-by** (its `Profile` 1, the four
2-second intervals of the fly-by at 238 to 256 fps): 3.0 to 3.4
DrawPrimitives2 calls and 203 to 259 draws a frame, 1.02 to 1.34 MB of
vertices copied (the whole context: 1.12 MB), 141 to 192 draws a frame
take a copy an earlier draw of the same call made ("vertex reuses"), 135
to 185 keep the stream binding, 220 to 236 KB of pushbuffer (indices 151
to 188 KB of it), 6.7 to 7.0 kicks, 2.27 to 2.40 ms a frame in the HAL,
of it 0.48 to 0.66 ms waiting (pushbuffer room 3 to 9 times a frame, 50
to 77 us each) and 0.50 to 0.64 ms in vertex copies and stream binds,
one 3 MB GPU copy a frame, as OpenGL's swap. **So Direct3D copies half
the bytes, not cheaper bytes**: both loops move 2.6 to 2.9 GB/s, the
BAR1 write rate under VFIO. The HAL's reuse inside a DrawPrimitives2
call (73 % of its draws) has no counterpart for GL's client arrays. In
command words the fly-by's OpenGL frame holds 77.8 thousand (the table's
76.0 K of 1024, 303 a draw, indices 49.4 thousand, state 28.4) against
the HAL's 56.7 thousand (227 KB over the context, indices 40.9, state
15.8): every OpenGL array draw sends its whole vertex binding (the 16
attribute formats, a fetch disable for each unused attribute, every
array's address and limit) and `VERTEX_ARRAY_FLUSH`, where the HAL keeps
a binding that did not change. The read-back after each copy is one
instruction, about 1.9 us a draw.

**Ring 0**: its samples are VMM's PIT reads (`out 43h`, two `in 40h`)
and interrupt returns (`out 20h`). The card raises no interrupt during
the fly-by (vfio-intx on the host: 0 over 5 s, either renderer). It
follows the kicks because nv50gl.dll asks the driver's anisotropy
setting at every batch's first textured draw and ages it with
`GetTickCount`, a PIT read here (docs/environment.md 5.18):

| Fly-by, 1024x768, one boot | fps (two runs) | kicks a frame | ring 0 in the profile |
| --- | --- | --- | --- |
| A' | 198.1, 199.1 | 17.8 | 6.8 % (1600 samples) |
| the anisotropy asked every 64 batches (experiment) | 197.6, 196.9 | 17.8 | 1.9 % (1600) |
| `GL_KICK_WORDS` 65536 | 147.7, 149.5 | 2.6 | 1.7 % (1600) |
| kicks inside a frame without a fence (experiment) | 200.9, 201.2 | 17.8 | |

None of the experiments is kept. The fly-by does not gain from the CPU
time the first one saves (the GPU's frame), the fence costs about 1 %,
and fewer kicks lose a quarter (the GPU starts late, and glFinish waits
2.77 ms a frame).

**The other programs' profiles** (build A'):

| | Quake III four (1200 samples, 4 runs) | Unreal Tournament 436 (1200, the second loop) | Quake 2 demo1 (1120, 8 runs) |
| --- | --- | --- | --- |
| nv50gl.dll | 50.8 % | 39.2 % | 64.7 % |
| glFinish's wait | 28.9 % | 13.8 % | 10.3 % |
| the read-backs after copies | 10.8 % (locked 6.8, raw 4.1) | 14.6 % (raw 13.8, locked 0.8) | 41.7 % (one a glEnd) |
| `memcpy` | 2.2 % | 1.3 % | 2.1 % |
| the game | quake3.exe 14.2 %, no module (0x031...) 3.5 % | Render 20.6 %, Engine 12.4 %, Core 4.9 %, OpenGLDrv 3.8 %, MSVCRT 2.3 % | ref_gl 3.7 %, quake2.exe 0.7 % |
| ring 0 | 29.8 % (a PIT routine of VMM 17.0, an IDE `rep outsw` 2.7: the console log Quake III writes) | 14.5 % (the PIT routine 5.8) | 29.2 % (the PIT routine 24.7) |

The PIT routine of the three games is another one than the
`GetTickCount` path (UT2003's runs never enter it): their own clocks by
all appearance, not traced.

**Without the read-back after a vertex copy** (build B against A', A B A
B A B A on one boot, a run each in turn, the second loop for Unreal
Tournament 436, host load 1.3 to 3.4, a browser on the host during the
Unreal Tournament 436 runs):

| Program | A' (with the read-back) | B (without) | Means | glFinish's wait a frame, A' to B |
| --- | --- | --- | --- | --- |
| UT2003 fly-by | 197.0, 197.3, 198.2, 196.7 | 199.9, 201.8, 199.4 | +1.6 % | 0.92 to 1.51 ms |
| UT2003 botmatch, 12 bots | 112.1, 113.0, 114.8, 112.7 | 125.2, 126.2, 123.9 | +10.6 % | 0.13 to 0.29 ms |
| Quake III 1.32 demo four | 277.8, 285.2, 281.4, 280.9 | 284.8, 287.4, 290.1 | +2.2 % | 1.12 to 1.58 ms |
| Unreal Tournament 436 CityIntro | 225.7, 223.1, 206.4 (load 2.5), 223.1 | 233.7, 230.3, 232.5 | +3.7 % (without the 206.4) | 0.88 to 1.45 ms |
| Quake 2 3.20 demo1 | 283.9, 284.5, 286.1, 287.0 | 371.3, 370.7, 371.7 | +30.1 % | 0.44 to 1.48 ms |

Wolfenstein was not run (no demo, its figures come from screenshots).
Every program's glFinish wait grows by about what the read-backs cost:
the CPU time saved comes back as time the CPU waits for the GPU, so at
1024x768 in the VM all four are limited by the GPU (Quake 2's profile
with B: `os_wait` 55.9 % of 560 samples, the draw's read-back gone,
where it was 41.7 %). The botmatch, the most CPU-bound of them, gains
most among the array programs, and Quake 2, whose read-back came once a
glEnd, nearly a third.

The fly-by's profile with B (1600 samples, 2 runs at 199.5 and 196.7
fps): `draw` 2.8 % (12.1 % with A'), `os_wait` 26.1 % (16.9 %), `memcpy`
20.2 % (17.8 %: the copy's stores wait where the read used to). The
Direct3D botmatch on the same boot, after the comparison (load 2.0 to
2.4): 126.5, 131.6, 121.0 fps. OpenGL's botmatch with B, 125.2, 126.2,
123.9, is within its spread.

**Ten minutes without the read-back** (B, the same boot): the botmatch's
command line without `-benchmark` (real time, the attract camera on the
twelve bots) for 600 s, ended by `exit` at the console: 81835 frames
(136 a second, with the read-back 73938, 121 a second), each swap
copied, none dropped, 26.6 million array draws and 203.7 GiB copied into
the ring without a read-back. No GL error, no entry without an
implementation, no `FAULT`, no fence timeout, no `[E]` line of the core,
no "OpenGL Error" in the game's log. Ten screenshots a minute apart show
the match with nothing stretched, missing or black. Quake 2's demo with
B: two screenshots in the demo, right. Every comparison run with B
(above) ended without a GL error, `FAULT`, timeout or `[E]` line.

Quake III's demo loop with B (twelve `demo four` in a row, a screenshot
about every 5 s, the same boot): 1260 frames each, 288 to 294 fps in the
loops without a screenshot (241 to 249 with one), no GL complaint, no
`[E]` line. The ten screenshots show the demo's fights and the loading
screen between loops with nothing missing or stretched. Not done:
Wolfenstein, Unreal Tournament 436 in screenshots, the test PC
([open-points.md](open-points.md)).

### The GeForce 8800 GT in the reference VM

The titles run on the GeForce 8800 GT (VBIOS 62.92.12.00.04, the
driver's thermal input set, [hw/card.md](hw/card.md) "The GeForce 8800
GT") in the reference VM on 2026-12-12, each started from rcagent with
its configuration files saved first and put back afterwards. Frame
rates with the driver's vsync off and no frame limit at 1024x768x32
unless the row says otherwise. Pictures are frames of the capture
device. The GTS 250 column is the figure on record, from an earlier
build and not run back to back, so a difference in it is no measure of
the card. Every title runs as on the GTS 250, and the session's logs
have no FAULT line. 3DMark2001 SE is in [its own section](#3dmark2001-se).

| Title | Run | The 8800 GT | The GTS 250 on record |
| --- | --- | --- | --- |
| 3DMark2000 v1.1 | the default benchmark, 1024x768x16 | all tests, the score in [its section](#3dmark2000-v11), the card named "NVIDIA GeForce 8800 GT (W98NV50)" | the same table |
| Quake III Arena 1.32 | `demo four` timedemo, pixel format 1 | 375.0 and 376.5 fps, `GL_RENDERER` "W98NV50 GeForce 8800 GT (NV92)", the demo right by eye | 322.8 to 324.9 (card B, 2026-11-23) |
| Quake 2 3.14 | `demo1.dm2` timedemo, full screen, the CD in the drive | 472.6 and 472.9 fps (641.5 at 800x600), the demo right by eye | 382.4 to 383.4 (card B, 2026-11-23) |
| Unreal Tournament 2003 demo | the fly-by on Antalus | Direct3D 296.2, 296.4 and 296.0 fps, OpenGL 261.8. Right by eye, torn as vsync off tears | Direct3D 249 to 250 (card B, 2026-11-16), OpenGL 212.9 to 213.7 (card B, 2026-11-23) |
| Unreal Tournament 436 | the intro fly-by's second loop with `timedemo 1` | Direct3D 235.8 and 234.6 fps (230.6 at the installed 1280x1024), OpenGL with the installed ini (one texture unit) 265.1 | Direct3D 229.8 and 218.5, OpenGL one unit 173.5 (card B, 2026-11-16) |
| Max Payne 1.05 | the launcher, the menu, the last save resumed | the launcher lists the 8800 GT with D3D Hardware T&L, menu and play right | runs (2026-11-07) |
| Max Payne 2 1.01 | the launcher, the menu, the last game continued | the shaders' play right | runs with shaders (2026-11-07) |
| Deus Ex 1.112fm | its intro, Direct3D | D3DDrv sees 230400K of video memory, the intro right | runs (2026-11-10) |
| Serious Sam: The First Encounter demo | its intro fly-by, OpenGL | right | reaches play (2026-11-27) |
| Shadows of the Empire demo | Play: the crawl, the level screen, the Battle of Hoth | right with vsync at "application". With vsync off the level screen tears into dark bands while the game redraws it | plays (2026-12-06) |

Not run on this card in the VM: the DOS games (a full-screen DOS box
in the VM can end in the VBIOS-image crash, [open-points.md](open-points.md)
"Crashes inside the VBIOS image, in the VM only"), which run on the
test PC (next section), Motorhead, Sega Bass Fishing, Wolfenstein, the
other Quake III-engine demos, Thief and the OpenGL test programs.

### The GeForce 8800 GT in the test PC: the DOS box and DOS games

**State: the DOS box round trip, Doom, Doom II, Duke Nukem 3D, Comanche
3's menus, `LFBTEST` and `VBEPACE` run as on the GTS 250, with no `[E]`
line in the driver's log and the desktop back at 1024x768x32 after each**
(the test PC on its present board, the 8800 GT in card A's place,
2026-12-12). Each program is started through rcagent from its PIF (the
Start menu's `Games` group, the MS-DOS Prompt's) or, for the kit's
`BENCH` tools, as a program with `C:\` as its folder. Keys go through
rcinput.vxd and every game is quit through its own menu. Pictures are
frames of the capture device on port 2 (the desktop cloned there), the
log is `NVLOG`'s. The configurations and saves were copied before and
put back afterwards. The GTS 250 column is the record above, on the
PC's previous board.

| Run | The 8800 GT | The GTS 250 on record |
| --- | --- | --- |
| MS-DOS Prompt: Alt+Enter 10 times (5 to full screen and back), a line typed in each state, then `exit` | every state shows its text (one full-screen entry "no signal" on the capture device, the box running), 5 releases by the mini-VDD, 10 mode sets answer 0 at the first try, the desktop back | the round trip of [testing.md](testing.md) |
| Doom (`Doom.pif`) | its demo, a new game on E1M1 walked, quit through Quit Game, 1 release, the desktop back | no defects seen |
| Doom II (`Doom II.pif`, `FDOOM.EXE`) | the same on MAP01 | no defects seen |
| Duke Nukem 3D (`Duke Nukem 3D.pif`) | VBE mode 103h with its linear framebuffer, the title, the menu, a new game on the first level's roof, quit. 5021 starts written as one, 4758 of them one frame after the one before (two minutes, mostly the title and menus) | 82 % one frame after the one before in play |
| Comanche 3 (`Comanche 3.pif`) | VBE mode 101h, the pilot roster and the duty roster (flights need its CD: "Melee Only without CD"), Request Leave. 4213 of 4219 starts one frame apart | played by hand |
| `LFBTEST 12` | VBE 3.0, 14336 KB, 19 modes, mode 112h at `f5000000` = BAR3 + 16 MiB, 0 of 307200 pixels differ, the eight bars in their frame on the screen, exit 0 | the bars in their frame |
| `VBEPACE 10 vm` | mode 103h, 7 pages. 299 retraces in 5 s, the retrace bit 399 us. Rows 434 us a page (0 ns a byte), columns 40 ns a byte | 399 us, rows 500 us a page, columns 96 ns a byte |

- **Every return to the desktop logs one `[W] disp: core init` line**:
  the display channel settles after 20 to 33 ms and the mode set
  answers 0 ([hw/display.md](hw/display.md) "The core channel").
- **The capture device's colours after a VBIOS graphics mode**: after
  Doom's and `LFBTEST`'s modes `capshot.py`'s frames of the desktop come
  in false colours (teal as purple). GDI's screenshot and `capshot.py
  --raw` have the right colours, so the plane swap was applied to frames
  the device decoded right ([environment.md](environment.md) 5.14).
- Not tried on this card: Hexen, Wolfenstein 3D and F-22 Lightning II.

### The bare-metal runs on the test PC

**State: every timedemo and benchmark completes, each of the three
first-group games ran 30 minutes and the Unreal Tournament 2003 demo
ten, with no GL error, no entry without an implementation, no `FAULT`,
no fence timeout and no `[E]` or `[W]` line in the driver's log. One
defect was found (the UT2003 demo's desktop after its Direct3D renderer,
fixed). 3DMark2001 SE scored 2.0 % under the test PC's score of
2026-11-15, 0.4 % of it the driver's (fixed) and the rest the PC's.
Gates 8.5 and 8.9 passed with these runs** (the test PC, 2026-11-18).
The test PC (card A, [hw/card.md](hw/card.md)) with its previous board,
its Windows 98 SE changed since 2026-11-15
([3DMark2001 SE](#3dmark2001-se)), the driver of 2026-11-18 with the ICD
(installed by `tools/remote/winupdate.sh`), desktop 1024x768x32 on the
capture device, every game full screen at the desktop's mode. The
driver's vsync setting off and no frame limit for the runs (`NVSET vsync
off fps none`, put back to `vsync app` afterwards). No restart during
the runs. Driven from the reference host through rcagent, pictures from
the capture device only, none during a measured run. Scripts, logs and
pictures are not in the repository.

**The games on the test PC.** Copied from the host with rcagent, nothing
installed: Quake III Arena as `C:\GAMES\Quake3` (the retail `pak0.pk3`
and the CD's 38-byte `q3config.cfg`, the 1.32 point release's
`quake3.exe` and `pak1`-`pak8`, the files of the VM's Quake III runs),
Quake 2 as `C:\GAMES\Quake2` (the retail CD's files without the
videos), the UT2003 demo as `C:\GAMES\ut2003demo` (the installer's
WinZip archive unpacked on the host: its members are the installed tree,
and the game runs from it with `-ini=`/`-userini=`, no installer run).
**Quake 2's CD check**: the retail 3.14 `quake2.exe` stops with "You
must have the Quake2 CD in the drive to play" without the CD in a CD-ROM
drive (`Sys_ScanForCD` looks for `install\data\quake2.exe` on a
`DRIVE_CDROM`, and the test PC's drive holds another disc). The 3.20
point release's `quake2.exe` (id Software's `q2-3.20-x86.exe` from the
GWDG mirror of ftp.idsoftware.com, sha256 2378de7c...6b4d4, read with
`unzip` on the host, whose `quake2.exe` has no such check) runs with the
retail 3.14 `ref_gl.dll` and `gamex86.dll`, so the renderer is the one
gates 8.1 and 8.2 accepted. The 3.14 executable is kept beside it as
`QUAKE2.ORG`. Return to Castle Wolfenstein and Unreal Tournament 436
were on the test PC already (`C:\GAMES`). Every file they write was put
back from copies taken first.

**Timedemos** (`timedemo 1`, the frame rate the game prints):

| Game | Run | Test PC | VM, card B (for comparison) |
| --- | --- | --- | --- |
| Quake III 1.32 | `demo four` (1260 frames), defaults, CD's config | **298.1, 298.9, 299.7** | 232.6-234.9 |
| Quake 2 (3.20 exe, 3.14 renderer) | `map demo1.dm2` (688-689 frames) | **381.7, 381.9, 382.0, 382.2** | 214.4-214.9 (3.14) |
| | `map demo2.dm2` (617 frames) | **383.5, 383.7** | - |
| Unreal Tournament 2003 demo | fly-by Antalus, Direct3D | **232.7, 233.1** (min 80.7, 111.3) | 249.3-250.4 |
| | fly-by Antalus, OpenGL | **197.4, 197.4** (min 98.8, 98.0) | 196.5-198.9 |
| | botmatch Antalus, 12 bots, Direct3D | **120.5, 119.0** | 130.7-136.5 |
| | botmatch Antalus, 12 bots, OpenGL | **113.6, 113.5** | 115.3-115.5 |
| Unreal Tournament 436 | intro fly-by, one whole loop, Direct3D (the test PC's ini) | **211.1** (14428 frames / 68.3 s) | 218.5, 229.8 |
| | the same, OpenGL, one unit (the ini with only `GameRenderDevice` changed) | **217.1** (16137 frames / 74.3 s) | 173.5 |

The VM's figures are of 2026-11-16, before the read-back after each
vertex copy went. Quake 2's demos are a second or two long (the load at
their start is in the figure). Return to Castle Wolfenstein 1.0 has no
demo (the single player's only reading is `cg_drawFPS`, below). The
UT2003 runs are the demo's `Benchmark\*-antalus.bat` command lines with
the VM's ini copies (the installed `UT2003.ini` with D3DDrv or
OpenGLDrv, its `User.ini`) as `-ini=`/`-userini=`, `CPU Speed=3066 MHz`
in every log. OpenGL is 85 % of Direct3D in the fly-by and 95 % in the
botmatch on the test PC (79 % and 86 % in the VM). The CPU-bound
botmatch is lower than the VM's on both renderers (the test PC's CPU on
its previous board, a Core i3 540, is slower than the reference host's,
[reference-setup.md](reference-setup.md) 4). The renderer picks pixel
format 1 and logs the same "Device supports" lines as in the VM, with
no "OpenGL Error" line.

**Thirty minutes each** (the driver's log ring cleared before, read
after, "swaps" are the ICD's own count):

| Game | What ran | Time | Swaps (dropped) | Driver log |
| --- | --- | --- | --- | --- |
| Quake III 1.32 | `demo four` as a timedemo in a loop (`set d1 "demo four; set nextdemo vstr d1"`): 358 timedemos at 299.0 to 299.8 fps, median 299.4 | 01:16:37-01:46:47 | 464718 (0) | 236 lines. No GL error, stub, FAULT, timeout, [E], [W] |
| Quake 2 | `demo1.dm2` and `demo2.dm2` in turn as timedemos (`nextserver` aliases): 984 demo plays (492 each), 856 million `glBegin` draws, 4.2 million program changes | 02:01:06-02:31:15 | 643845 (0) | 227 lines, the same |
| Wolfenstein 1.0, single player | the intro movie, then a saved game loaded every 3 minutes from the console (`loadgame`, ten loads below), `com_maxfps 0`, `cg_drawFPS 1` | 02:31:41-03:02:13 | 607706 (0) | 271 lines, the same |
| UT2003 demo, OpenGL | the botmatch's command line in real time (no `-benchmark`, sound on, the attract camera) for 600 s, `exit` at the console | 03:11-03:21 | 74376 (0) | 1218 lines, the same. The game's log no "OpenGL Error" |

Wolfenstein's ten loads are the autosaves of escape1, village1, crypt1,
tram, escape2 and crypt2, and four saves of a played game, AAA, BBB, CCC
and quicksave. `cg_drawFPS` 150 s after a load: escape1 190, village1
266, crypt1 235, tram 571, escape2 190, crypt2 400, the four saves 181,
285, 266 and 500 fps (escape1's cell door: 142-160 in the VM).

The loops reload their maps all the time (Quake 2 984 times, Quake III's
demo restarts 358 times), so textures, programs and buffers are created
and freed throughout, as well as drawn. Wolfenstein's console after a
`loadgame` stays down in some loads and was closed with its key (a
capture frame read for its background). The pictures (capture frames
every five minutes and after every load) look right, not looked at in
motion.

**Also on the same boot, all clean in the log**: `gltest light texgen
cube material texmat combine combine4`, 207 checks, 0 failures (the
build had no `mtex4` group: gl/ reported two texture units then).
3DMark2001 SE twice (19981, 19981 against 20395 on 2026-11-15, [The test
PC's 2 %](#the-test-pcs-2--ours-in-part-fixed)). Two Quake 2 instances
full screen at once by mistake (a run started while the previous one
still waited at its console): the first minimised itself, the second ran
its timedemo at 198.8 fps, the first came back to full screen when
focused and drew again, both quit cleanly, no log line beyond the swaps
"with nothing visible" (79476) of the minimised one. The UT2003 demo's
desktop after its Direct3D renderer was found here: [Unreal Tournament
2003 demo](#unreal-tournament-2003-demo-v2206), "Direct3D".

**Not about the driver**: the test PC's taskbar gathers empty buttons
(fifteen after these runs) for programs started and ended through
rcagent.

**On the test PC's board of today** (ASUS P8Q77, Core i5-3470,
[reference-setup.md](reference-setup.md) 4) with the driver of
2026-11-29: the Unreal Tournament 2003 demo, the Unreal Tournament 2004
demo, Serious Sam: The Second Encounter and Soldier of Fortune II ran
without a fault, played by hand (2026-11-30). With the 0.10.0 kit
installed through the INF, Quake III 1.32's `demo four` as a timedemo
(the PC's own config, started through rcagent with `+timedemo 1 +demo
four`)
ran 1260 frames in 3.3 s, 383.7 fps, with no `[E]` line in the driver's
log (2026-12-08).

**Every title of the Start menu starts** (card A, the driver of
2026-12-05): every title of [tests/games.md](../tests/games.md) "On the
test PC" starts from its Start-menu shortcut to its menu or intro, seen
in GDI screenshots (2026-12-05), except Motorhead, which asks for its
CD, Quake 2, whose installed configuration picks its software renderer
(a black GDI screenshot, the game running), and Humus' volumetric fog
demo, which imports `vorbisfile.dll` and `OpenAL32.dll` (neither on the
PC). The [Shadows of the Empire demo](#star-wars-shadows-of-the-empire-demo)
plays with the driver of 2026-12-06.
NVIDIA's shadow-volume demo imports `MSVCP71.DLL` and `MSVCR71.DLL`:
with Max Payne 2's copies beside it, it draws its shadowed figure. Doom,
Doom II, Duke Nukem 3D, Hexen and Wolfenstein 3D run full screen from
their PIFs and quit through their own keys given by rcinput.vxd
(2026-12-06). The other DOS games on the games disk are not tried,
apart from [Comanche 3](#comanche-3). The
DX6/DX7 and DX8 titles still to choose are an open item
([open-points.md](open-points.md)).

### The test tools' own quirks

What the project's tools do that is not the driver, so nobody chases it:

- **d3dtest's line scene differs in 11 pixels** from D3D's rules: the
  HAL draws lines with the hardware's (GL) rules, and D3D draws the last
  pixel (LASTPIXEL) and picks rows differently in places. Reported as a
  known gap, not a failure (2026-11-03).
- **d3dtest against the RGB device**: the RGB device is not exact on
  edges through pixel centres, so the comparison scenes keep their
  vertices off the pixel grid. Scenes whose texel edges fall exactly on
  pixel centres pick different texels on the two devices (a first DX7
  Z-lock scene had one on pixel row 9, 16 rows for 8 texels, "MODULATE
  across textures" on rows where 20 rows covered 8 texels): those were
  test geometry faults, fixed in the test.
- **A quad of constant z does not store exactly z**: d3dtest's first
  Z-lock scene drew each of 480 rows as an XYZRHW quad at its depth
  (ZFUNC ALWAYS). 69440 of 307200 pixels came back one step off (z = 0.5
  read 0x7fff), on the CPU path and the card alike: the rasterised depth,
  not the conversion. A depth Clear stores the float as given, and the
  scene uses clears since.
- **ddtest's primary and surface checks on a 16-bit desktop** failed (1
  of 121 and 0 of 121 right) until their expectations followed GDI's
  16-bpp read rule (runtime.md §11, 2026-11-10): the test's, not ours.
- **ddtest's first blit test next to a 1x1 window** failed at 640x480x32:
  the desktop repainted the region after the blit (a mode change makes
  Explorer repaint asynchronously). With the window covering the screen
  and its messages pumped, as a full-screen program does, every mode
  passed (2026-11-02).
- **ddtest's vsync checks assumed 60 Hz.** On a monitor at 75 Hz they
  read 60 waits in 800 ms against an expected 799 until they followed
  the measured frame (2026-11-09). Its GetScanLine check samples by
  time.
- **ddtest and d3d8test store settings while they run** (SETTINGS_SET
  stores in the registry) and put the found values back only at their
  end, so a run cut short leaves a case's value: the likely source of a
  vsync "on" found stored on 2026-11-12. d3d8test's `present` measures
  every interval since the runtime offers them all (2026-11-15).
- **d3d8test fsaa at 8x** leaves the scene's diagonal edge out: two
  sample positions lie on it.
- **ddtest without SSE2** (`-cpu pentium3`): the HAL refuses to load
  ("this CPU has no SSE2"), DirectDraw runs unaccelerated, 73 failures:
  expected.
- **Console tools** (nvblit and the like) need `start /m`, or their
  window's repaint on exit erases the drawing.
- **Typing into the Run dialog** remotely needs a Delete before Enter: it
  completes from its history.
- The programs' current line counts are in [testing.md](testing.md)
  section 8. A run is judged by its failure count, not by a count.

### Program bugs that are not ours

- **BumpEarth** (DX7 SDK): fails on any device rebuild (`MF_ENABLED`
  test on a checked menu item).
- **Tutorial Enumerate** (DX7 SDK): system-memory Z buffer for the T&L
  HAL device.
- **3DMark2001 SE Advanced Pixel Shader**: the 1-pixel horizon lines
  (its water mesh is open at the far edge, and a Radeon X800 Pro shows
  them too).
- **Deus Ex**: its log is never flushed (cut at 4096 bytes), so it says
  nothing about a hang.
- **Unreal Tournament 436 and Deus Ex 1.112fm, OpenGLDrv**: fault in
  KERNEL32 at start-up on a `GL_EXTENSIONS` of 1000 to 1023 bytes ([The
  `GL_EXTENSIONS` bound](#the-gl_extensions-bound-of-the-unreal-engine)).
- **Quake III's `r_primitives 3`** passes the unit's number as the
  target of `glMultiTexCoord2fARB`, which gl/ takes
  ([Quake III Arena](#quake-iii-arena-111-and-132)).
- **The Quake III-engine demos' array-lock errors** and **Medal of
  Honor's `glOrtho`** ([The Quake III-engine
  demos](#the-quake-iii-engine-demos)).

