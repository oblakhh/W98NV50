# Gate log

Here you find every phase gate the driver has passed: when it passed,
the evidence in one or two lines, and who signed it off. The exit
criteria themselves are in `docs/design.md` "Phases and gates". The full
evidence rows, including the runs that did not pass a gate, are archived
unchanged in `docs/history/gate-log-2026-11.md`, and the dated hardware
entries behind them in `docs/hw/history.md`. A gate is passed only when
its exit criterion is met, the evidence is recorded and the maintainer
has signed it off. Where a criterion asks for a right picture, a person
judges it by eye on a monitor or the capture device.

The tracks beside the phases (native modesetting and clone, the driver
tab, stabilisation, the mini-VDD) have no gate rows. Their steps and
evidence are in `docs/history.md` and the archived plans under
`docs/history/plans/`.

| Date | Gate | Evidence (summary) | Signed off |
| --- | --- | --- | --- |
| 2026-12-03 | 8.6 Quake III-engine games | On the demos, by the decision of 2026-12-03 (`docs/history.md` "Decision log"): the five demos (Elite Force with Holomatch) reach play in the reference VM at GL 1.1 to 1.4.0 with no stub, `FAULT` or fence timeout, Soldier of Fortune II also on the test PC (`docs/compat.md` "Overview", the demos' row). `gltest` with every scene group, 0 failures (`docs/testing.md` 8.2). Not run: ten minutes of play, timedemos, each extension off | the maintainer |
| 2026-12-03 | 8.8 Serious Sam | On the demos, as 8.6: The First and The Second Encounter reach play in the reference VM at GL 1.1 to 1.4.0, the maintainer played both (`docs/compat.md` "The Serious Sam demos: the revolver's flash and the dips"), The Second Encounter also on the test PC. `gltest` as 8.6. Not run: the benchmark reports in the "normal" and "quality" presets, a check of the lens flares' occlusion | the maintainer |
| 2026-11-18 | 8.5 Bare metal and soak | The test PC, card A, the build of 2026-11-18: Quake III 1.32 `demo four` 298.1-299.7 fps, Quake 2 `demo1`/`demo2` 381.7-383.7, Wolfenstein 190-571 fps. 30 minutes of each game with 0 swaps dropped and a clean log. 3DMark2001 SE 19981 against 20395, of which 0.4 % the driver's (fixed), the rest the PC's | the maintainer |
| 2026-11-18 | 8.9 Unreal Tournament 2003 | VM, card B: the demo's fly-by 196.5-198.9 fps on OpenGL against 249.3-250.4 on Direct3D, botmatch 115.3-115.5 against 130.7-136.5, a 610 s botmatch. The test PC: fly-by 197.4 OpenGL / 232.7-233.1 Direct3D, a ten-minute botmatch with 0 frames dropped. `gltest light texgen cube material texmat combine combine4` 207 checks, 0 failures (`gltest mtex4` does not exist: two units are reported). The Direct3D exit defect is fixed (`d3d8test exit` 0 failures on the test PC) | the maintainer |
| 2026-11-17 | 8.1 Quake 2 in a window | VM, card B: `demo1` timedemos in windows at 640x480 and 1024x768, `gltest` 589 checks 0 failures (G6). The maintainer played `map mine1` in an 800x600 window after the flat-shading fix (*looks excellent*) | the maintainer |
| 2026-11-17 | 8.2 Full screen | VM: Quake 2 full screen at 640x480 to 1600x1200 and 640x480x16, `gl_swapinterval` 0 and 1, `vid_fullscreen` toggled ten times, Alt+Tab, a full-screen DOS box. `gltest swap` 0 failures. The maintainer's look | the maintainer |
| 2026-11-17 | 8.4 Return to Castle Wolfenstein | VM: the single player's intro and escape1 played, village1's fog. `gltest fog fogdist aniso` 0 failures. After the locked-array fix the maintainer's look at escape1 (*perfect*). The multiplayer `checkpoint` timedemo was dropped from the gate | the maintainer |
| 2026-11-17 | 8.7 Unreal and Unreal Tournament | VM: Unreal Tournament 436's intro fly-by 188.7-191.4 fps with two units, a botmatch, 16 bpp, windowed and full screen. `gltest combine combine4 lodbias texlod edge` 147 checks 0 failures. The black light-source flicker is the game's own lightmap uploads, accepted. Unreal is not supplied, so its fly-by did not run | the maintainer |
| 2026-11-16 | 8.3 Quake III Arena | VM: 1.11 `demo001` and 1.32 `demo four` complete with defaults (233.9-237.2 fps) and every listed variant. q3dm0's mirror and portal right. `gltest` 777 checks 0 failures. The maintainer's look at `demo four` and q3dm0 | the maintainer |
| 2026-11-15 | 8.0 OpenGL foundations | Card B: `gl-gpu` 327 checks 0 failures. VM: OPENGL32.DLL loads nv50gl.dll, `gltest basic xform raster read pf` 352 checks, `swap` 9, `crash` 4, 0 failures. `gates.sh` 0 failures. 3DMark2001 SE 23432 | the maintainer |
| 2026-11-07 | 6 Shader model 1 | 3DMark2001 SE all 17 tests on the card, 6585 3DMarks. d3d8test 195 checks 0 failures (vs 1.1, ps 1.1-1.4). Max Payne 2, Max Payne, the UT2003 demo. 35 of 36 DX8.1 SDK Direct3D samples | the maintainer |
| 2026-11-07 | 5 Direct3D fixed function | All 27 DX7.0a SDK Direct3D samples and the five tutorials. 3DMark2000 default benchmark 4306 (4318-4320 after the fixes). d3dtest 125 checks and ddtest 0 failures. The maintainer watched 3DMark2000 and played Unreal Tournament | the maintainer |
| 2026-11-03 | 4 Shader compiler on the card | `make hw-test`: 160 of 160 fixtures match the interpreter bit for bit, `ff` 8110 checks, `nv50` 3027 runs plus 24 linked vs_1_1 -> ps_1_4 draws, 0 failures | the maintainer |
| 2026-11-02 | 3 DirectDraw HAL | DX7.0a SDK DirectDraw samples (DDEx1-DDEx5, Donuts, Stretch, Wormhole, FSWindow) and Dink Smallwood 1.08 run. `ddtest` 171 checks 0 failures | the maintainer |
| 2026-11-02 | 2 Accelerated desktop | `gdibench matrix` 15 modes (640x480 to 1600x1200 at 8/16/32 bpp) with 0 pixels different from the DIB engine. `gdibench soak 60`: 2.9 million operations, 5 live mode switches | the maintainer |
| 2026-11-01 | 1 GPU core over VFIO | `nv50tool fill-test` and `stress` verified pixel-exact by read-back (read-back counts as "on screen" for phase 1). 1 h `nv50tool stress 3600 3 1` clean (`docs/hw/bringup.md` "Stress results") | the maintainer |
| 2026-11-01 | 0 Setup and reconnaissance | `ref/dumps/2026-11-01-vbe-modes.txt`, `2026-11-01-after-modeset.txt`, `2026-11-01-after-3d.txt`. `nv50tool info` reads BOOT0 over VFIO (`docs/hw/card.md`) | the maintainer |
