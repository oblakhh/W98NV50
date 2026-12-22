# Applications: what each one does and needs

Here you find what each game, benchmark and sample program does on
W98NV50: how it draws, what it asks of the driver, the driver changes it
caused, its measured scores, and the bugs that are its own. The list of
titles with their results is [GAMES.md](../GAMES.md). How to start and
steer each title in a test run is [tests/games.md](../tests/games.md),
the SDK samples one by one are in
[tests/sdk/README.md](../tests/sdk/README.md). How the DirectX runtime
behaves is [ddi/runtime.md](ddi/runtime.md), the card is in [hw/](hw/),
and the open items about applications are in
[open-points.md](open-points.md), section "Applications".

Evidence in parentheses names the method and the date. The machines are
described in [hardware.md](hardware.md). "The VM" is the reference VM:
Windows 98 SE with the DirectX 9.0c runtime and a GTS 250 passed
through, or the 8800 GT where a line says so. "The test PC" is the
bare-metal PC with a GTS 250, or the 8800 GT where a line says so.
Captures, logs and scripts are not in the repository. Superseded results
are in the archive: the scores by build in
[history/benchmarks-2026-11.md](history/benchmarks-2026-11.md), the
OpenGL programs' runs at each GL level in
[history/opengl-runs-2026-11.md](history/opengl-runs-2026-11.md).

## How applications are run and judged

- **Judged by** frames read out of VRAM (`tools/vm/fbdump.py`), frames
  of the capture device (`tools/vm/capshot.py`), a person watching the
  screen, and the test tools (ddtest, d3dtest, d3d8test, gammatest).
  Input and steering: [tests/games.md](../tests/games.md).
- **Host load moves benchmarks** by 5 to 12 % in the single-vCPU guest
  ([environment.md](environment.md) 5.19). The guest's clocks run 3.8 %
  slow under load (runtime.md §15), so frame counters inside it read
  high.
- **Vsync and clocks**: the scores here are taken with the driver's
  vsync off and no frame limit, since at "application" every 3DMark2001
  game test runs at the refresh. The card runs at the VBIOS's boot
  clocks ([hw/basics.md](hw/basics.md) "Clocks").

## Benchmarks

### 3DMark2000 v1.1

DirectX 7, fixed function, hardware T&L. 
All 20 tests of the default benchmark (1024x768x16, 16-bit
textures and Z, triple buffering) run and look right: **20318**
3DMarks with a GTS 250 (the VM, vsync off, the screen read with
`fbdump.py`, 2026-11-09), **21801** with the 8800 GT (the VM, the score
window by GDI screenshot, 2026-12-12). With every flip waiting for the
vertical blank it scores about 4310.

- **A full-screen Blt from system memory onto the back buffer.** With
  `DDCAPS_CANBLTSYSMEM` advertised the runtime does not fall back to its
  emulation for a Blt the HAL declines (runtime.md §2), so the HAL does
  every plain same-format SRCCOPY from system memory onto video memory.
- **More than 4096 surface handles at once** (mip levels count). A
  release names only the top surface, and video-memory surfaces get no
  release at all. The HAL frees an entry with its top surface and on
  DestroySurface, in a table of 16384.
- **Vertex spikes on the monks**: the G92's vertex fetch keeps data
  across draws, so the HAL sends `VERTEX_ARRAY_FLUSH` after every copy
  into its vertex ring.
- **DDHELP after its exit** faulted in the HAL reading a surface copy in
  the dead process's heap. The HAL checks the owner first.
- The triple-buffered chain's render-target handles cycle 1, 2, 3
  (runtime.md §2). Its caps list shows range fog, edge antialiasing and
  FSAA "No".
- **Its CPU test runs on the test PC.** In the VM it reports that it
  cannot run, which is QEMU's matter, not the driver's. The Image
  Quality tests and runs at 32 bpp are not run.
  The GPU's temperature under it is in [hw/gts250.md](hw/gts250.md), what
  the VBIOS did after a run on the VESA path in
  [hw/display.md](hw/display.md).

### 3DMark2001 SE

DirectX 8.1: vertex shaders 1.1, pixel shaders 1.1 to 1.4. 
The default benchmark at 1024x768x32 with D3D hardware T&L, vsync off and no frame
limit (`tools/vm/run3dm.sh` sets both itself: a 30 fps limit left in the registry once gave 3299).

#### Scores

| Setup | 3DMarks | Evidence |
| --- | --- | --- |
| The VM, a GTS 250, quiet host | **23381, 23370** | one boot a run, 2026-11-18 |
| The VM, the 8800 GT (VBIOS 62.92.12.00.04, boot clocks 399.6 / 810 / 499.5 MHz) | **26250** | `run3dm.sh`, 2026-12-12. 19745 with the VBIOS's thermal divider on ([hw/8800gt.md](hw/8800gt.md) "The halved core clock") |
| The test PC (Core i5-3470), a GTS 250 (VBIOS 62.92.89.00.07), all 21 tests of the Pro edition | **23060** | 3DMark's score and details windows through RCAGENT, 2026-12-12 |
| The test PC, the 8800 GT in the GTS 250's place, the same build and tests | **27013** | one run right after the GTS 250's, 2026-12-12 |
| The test PC, a GTS 250, the driver at 0.12.0 | **23094** | read off 3DMark's score window, 2026-12-19 |
| The same PC and card, ZBIAS's slope factor on DX7 and DX8 contexts only (the HAL's rule), and factor 0 on every interface | **26857**, 26744 with factor 0 | one run each, one boot each, back to back, 2026-12-13 |
| The test PC on its previous board (Core i3 540), a GTS 250 | **19981, 19981** | two runs back to back, 2026-11-18 ("The test PC's 2 %" below) |
| The VM, a GTS 250, forced FSAA, transparency antialiasing off | 4x **12466, 12450**, 8x **8589, 8576** | 2026-12-02, [Transparency antialiasing](#transparency-antialiasing) |

The latest per-test figures (fps unless named: game tests low / high
detail, fill rate single / multi texturing in MTexels/s, high polygon
count 1 / 8 lights in MTriangles/s, point sprites in MSprites/s). The
test PC's figures on its previous board are in the archive.

| Test | The VM, a GTS 250 (23432, 2026-11-15) | The VM, the 8800 GT (26250, 2026-12-12) | The test PC, a GTS 250 (23060, 2026-12-12) | The test PC, the 8800 GT (27013, 2026-12-12) |
| --- | --- | --- | --- | --- |
| Car Chase | 325.0 / 157.6 | 375.4 / 161.9 | 323.0 / 152.0 | 378.4 / 161.7 |
| Dragothic | 332.0 / 189.6 | 377.4 / 196.8 | 327.3 / 185.3 | 393.6 / 212.6 |
| Lobby | 335.8 / 189.6 | 401.6 / 208.4 | 331.1 / 187.8 | 407.3 / 215.3 |
| Nature | 138.4 | 168.3 | 137.1 | 171.4 |
| Fill rate | 3039.9 / 13522.5 | 3508.1 / 12663.4 | 2989.9 / 13521.9 | 3506.6 / 12683.6 |
| High polygon count | 143.9 / 81.5 | 158.1 / 76.6 | 147.5 / 81.7 | 162.8 / 76.2 |
| EMBM | 539.2 | 694.2 | 533.6 | 696.5 |
| DOT3 | 279.7 | 347.3 | 275.9 | 350.2 |
| Vertex Shader | 303.2 | 381.3 | 302.6 | 376.7 |
| Pixel Shader | 670.4 | 811.2 | 664.0 | 776.3 |
| Advanced Pixel Shader | 280.4 | 331.8 | 277.3 | 332.4 |
| Point sprites | 36.5 | 57.2 | 37.3 | 59.6 |

- **The 8800 GT against the GTS 250** on the test PC (117 %, one build,
  the cards swapped between two runs): multi-texturing fill and the
  8-light polygon count fall to 94 and 93 %, the work of the texture
  units and shader cores, which the 8800 GT has in 7 of 8 TPCs at the
  same clocks. Single-texturing fill rises to 117 %, the shader and bump
  tests to 117-131 %, the game tests to 106-125 %, following the memory
  clock, 499.5 against 399.6 MHz ([hw/8800gt.md](hw/8800gt.md) "The GeForce
  8800 GT"). Point sprites run at 160 %, more than the memory clock
  explains. The GPU reads 55 C idle and 72 C after a run.
- **ZBIAS's slope factor** does not move it: with factor 0 Lobby's flip
  counts agree within 0.6 %, and its bullet holes and plaster patches
  look alike (the test PC, the 8800 GT, 2026-12-13). A slow Lobby (135
  and 80 fps) comes from forced FSAA ([FSAA](#fsaa)).
- **The test PC's boards**: the present one lifts the game tests by 3 to
  28 %, while the GPU-bound tests stay within 2 %. The VM and the test
  PC agree within 1-5 % on the GPU-bound tests, two GTS 250 boards
  within 1-3 % ([hw/gts250.md](hw/gts250.md) "The two boards").
- **What the HAL's features cost**, each A/B in one boot on a quiet host
  (2026-11-09 and 2026-11-14): the HAL lock -0.05 %, inside the 0.5 %
  spread between runs. The structured-exception frame -0.21 % (its own
  cost 4.2 ns an entry, the rest not explained). The SSE2 build of the
  HAL +1.2 % against x87. Hardware point sprites 35.8 MSprites/s against
  12.0.

#### The test PC's 2 % (ours in part, fixed)

The test PC on its previous board scored 2.0 % less on 2026-11-18 than
three days before. With the two builds alternating in the VM the
driver's share is about 0.4 % (23184 against 23283), the rest the PC's
BIOS defaults (EIST and C1E likely on). The driver's share was the
HAL's program lookup (`hal32/design.md` section 22): Car Chase
high now spends 106.4 us a frame there instead of 160.7.

#### What it does that mattered

- **It numbers lights freely, above 31.** Lights dropped from 32 up left
  Dragothic's rider black. The HAL keeps 128 light slots keyed by the
  application's index.
- **Nature needs Q8W8V8U8** (512x512, 3 levels) for its lake: a ps 1.0
  `texm3x3vspec` water shader behind the fixed-function vertex shader,
  FVF 0xA80442. Without the format it says "device does not support bump
  normal maps". The lake needs fog behind a pixel shader too.
- **No state blocks, no vertex declarations.** On a driver without
  vertex shaders its shader tests run on the runtime's software vertex
  processing.
- **One context per test**, so the HAL's per-context profile is one
  test's total: 258 kicks a frame in one test, up to 17 pushbuffer waits
  a frame in Lobby, 0.1 Lock calls a frame (its vertex buffers live in
  the runtime's system memory).
- **"DestroySurface entered while DrawPrimitives2 is inside"** is the
  cleanup of a process that died inside DrawPrimitives2 (runtime.md §5).
  A log line of 280 characters once hung the fill-rate test
  (runtime.md §10).
- **"10-11 starts a second" on a loading screen is no stutter**: such a
  flip log window ("600 in 7171 ms, 66 starts written") holds a 4 s
  pause without any Flip. While it flips, a start is written once per
  refresh (a per-flip trace, 2026-11-10).

#### Advanced Pixel Shader: flashing blocks on the water (ours, fixed)

Small white or black boxes flashed on the water in about 20 % of
frames: groups of 2x2 quads of a nearly uniform wrong colour, a
half-warp at a time. The water is ps 1.4, 87 NV50 instructions, five
texture fetches (two dependent), ending in `mul r0, r0, c0`.

- **First cause**: the HAL re-bound its constant buffer before every
  upload, which let the next draw's c0 reach the water draw still
  running. It binds the four constant buffers once, and CB_ADDR and
  CB_DATA between draws are enough on the card (PsDebug 8 on the test
  PC, d3d8test's "ps_1_4: 128 draws, c0 set before each").
- **Second cause**: the backend placed texture register blocks across
  aligned groups of four, and the G92 waits for a fetch only through the
  group of its first register ([hw/3d.md](hw/3d.md)). With the blocks on
  multiples of 4, 0 blocks in 110 1:1 frames, against 18 with the old
  placement (2026-11-08).

#### Advanced Pixel Shader: 1-pixel lines at the horizon (not ours)

Dark-blue 1-pixel lines a few rows under the water's far edge are the
benchmark's own: a Radeon X800 Pro shows them too (2026-11-09). The
water mesh is open at its far edge (7 T-junctions, 134 open edges), and
the cracks the later objects leave lie under alpha-tested vegetation
sprites (DXT5, ALPHAFUNC GREATEREQUAL 0x80) whose alpha is below the
reference there. With the captured texels and states D3D's alpha test
keeps 0 of 149 fragments at the gap pixels, as the card does. d3d8test's
12 alpha-test scenes stay from the search as regression tests.

#### Vsync off: the stutter in the fill-rate tests (ours, fixed)

With vsync off the fill-rate tests stuttered while the score stayed: the
flip log showed one new display start per refresh or only 4-8 a second.
Under "latest wins" the CPU submitted as many frames per refresh as the
256 KB pushbuffer holds. The HAL keeps the CPU at most two frames ahead
(`hal32/flip.c` `flip_lead`): multi-texturing fill runs at 268 fps with
60 starts a second, and the score does not move (2026-11-10).

#### FSAA

Forced 4x through the driver's `fsaa` setting, per test, with the 1x
figures of the same day in parentheses (the VM, a GTS 250, 2026-11-10):

| Test | 4x uncompressed (9259) | 4x colour compressed (10338) | 4x colour and Z compressed (12249) |
| --- | --- | --- | --- |
| Lobby low/high | 104.6/71.6 (333.6/185.7) | 120.7/78.9 | 145.2/98.8 |
| Dragothic high | 89.1 | 96.3 | 111.8 |
| Nature | 49.1 (135.1) | 55.9 | 62.3 |
| Fill rate single/multi | 742.5/4409.1 (2969/13523) | 2266.4/11088.0 | 2305.2/11888.3 |
| High polygon count | 84.1/56.4 (143.2/80.6) | 88.8/58.5 | 96.1/62.5 |
| EMBM, DOT3 | 163.5, 87.4 | 181.6, 100.6 | 203.5, 114.9 |
| Vertex, Pixel, Advanced Pixel Shader | 114.1, 206.0, 122.2 | 120.2, 251.5, 140.2 | 128.7, 332.6, 171.3 |
| Point sprites | 14.7 | 15.0 | 15.1 |

Uncompressed, single texturing is exactly a quarter of 1x: the fill test
is bound by memory bandwidth ([hw/3d.md](hw/3d.md) "Multisampling" and
"Compression"). Colour compression gains the game scenes 10-16 %, Z
compression the rest. Z stays Z32_FLOAT, with no typed VRAM heap
([history.md](history.md), 2026-11-10). The current forced 4x and 8x
scores are in "Scores" above.

### DX9 titles

Direct3D ends at DX8.1 ([architecture.md](architecture.md)), so these
are not run. **3DMark03** lists Windows 98 SE and runs there with DX9
cards, but needs shader model 2 for most tests. **Far Cry 1.3x** and
**early Half-Life 2 builds** listed 98 SE at release (whether they run
without KernelEx is not checked). **3DMark05 and 3DMark06** require
Windows 2000 or XP.

## Games

### Deus Ex (v1.112fm)

The Unreal engine 1100 (`DEUSEX.log`: compiled 2001-01-29). **Needs**:
its Direct3D renderer D3DDrv is a DX7 renderer (ContextCreate interface
3) with fixed function and a gamma ramp. Its OpenGL renderer needs what
Unreal Tournament's does, with the same bound on `GL_EXTENSIONS`.

#### Direct3D

- **Saved games load and play** ("NYC - Liberty Island", the "UNATCO
  Training Course", 640x480x16, the VM, 2026-11-10). A hang leaves the
  "Recovery Mode" dialog at the next start ("Run Deus Ex" goes on).
  With the 8800 GT D3DDrv sees 230400K of video memory.
- **Loading a save copies it** (8 MB here) into `Save\Current`, which
  on a disk in PIO mode looks like a hang at "LOADING" followed by a
  minute at about 10 fps. With the disks in DMA mode loads and play are
  normal ([environment.md](environment.md) 5.18).
- **Gamma**: the game sets its brightness ramp at start (mid-grey 128 to
  161). Killed with the ramp set, the identity is back at once.
- **Its log** (`DeusEx.log`) is cut at 4096 bytes, never flushed, so it
  says nothing about a hang.

#### The OpenGL renderer

`System/OpenGlDrv.dll` (110592 bytes, linked 2000-12-21) is of the same
family as [Unreal Tournament's](#unreal-tournament-436-the-opengl-renderer),
with the same driver and wgl names. Beyond that renderer it looks for
`GL_EXT_fog_coord` (and binds `glFogCoordPointerEXT`). It plays a saved
game and asks for the same twelve names as Unreal Tournament, with no
"Missing function" and no GL error (the VM, a GTS 250, 2026-11-23). With
`UseS3TC=True` it asks for the compressed `ARB` entries, but its
packages are paletted, so nothing compressed is uploaded. At GL 1.4.0
it takes `GL_EXT_fog_coord` and `GL_EXT_secondary_color`, and its logo
makes a pixel program with the colour sum that looks alike without it
(capture frames, 2026-11-28). A fogged level is not captured
([open-points.md](open-points.md)). It faults at start-up on a
`GL_EXTENSIONS` of 1000 to 1023 bytes ([The `GL_EXTENSIONS` bound of
the Unreal engine](#the-gl_extensions-bound-of-the-unreal-engine)).

### Dink Smallwood 1.08

RTsoft, freeware, started through its DFArc2 front end with True Color and Windowed off.
**Needs**: DirectDraw, a 640x480x8 flip chain with a palette.

It plays by hand (the VM, 2026-11-02 and 2026-11-08): the title screen,
Dink's house, walking, dialogue, the in-game menu over the dimmed scene,
and the quit back to the desktop's mode. 600 flips take 10.04 s by the
guest's clock (59.7 a second), every one seen taken on the line
counter. The game's own pointer shows and the hardware cursor is hidden.
The palette is right on the native LUT, in clone mode on both screens,
and with the framebuffer at VRAM 1 MiB.

### Driver demo

GT Interactive, 1999, the build of 1999-07-25 (`Game.exe`, the Miami
"Demo Chase"). Its `Config.exe` chooses the Direct3D HAL, 640x480x16
and "Use 8bit texture support", which it offers only when the HAL lists
P8. **Needs**: DX6 fixed function through IDirect3DDevice2
(ContextCreate interface 2), colour keys.

- **Paletted textures**: with P8 listed it makes its 256x256 city
  textures P8 and gives each its own palette (`SETPALETTE` palettes 1 to
  3 at the start, flags 0x381, no alpha palette). Without P8 it makes
  them A1R5G5B5 (the VM, the 8800 GT, 2026-12-21).
- **The black band (ours, fixed in part)**: it flips with
  `DDFLIP_NOVSYNC` and clears its back buffer with a `DDBLT_COLORFILL`
  every frame, then draws. Under the driver's vsync off the back buffer
  can still be on screen until the take point
  ([hal32/design.md](../hal32/design.md) section 7), so the black fill
  showed as a band from the line the fill landed on to the line of the
  frame's resolve, with `PalTextures` 0 and 1 alike, and moved from
  capture to capture of the static game-over screen. The flip log
  counted 7911 fills onto memory on screen in 9984 flips. Fills onto a
  back buffer now go into its shadow (section 13): the attract chase
  shows no band in 9 captures in a row, and the log counts 1 such fill
  (before the first draw) in 2804 flips. The mission was not captured
  with the fix. Its intro still draws
  through a Lock every frame and shows a thinner band:
  [open-points.md](open-points.md) "DirectDraw and Direct3D" (the VM,
  the 8800 GT, 2026-12-21).

### Final Fantasy VIII demo

Square, the PC demo of 1999-10-25 (`FF8.exe`), Direct3D HAL at
640x480x16 full screen as its installer sets it. **Needs**: DX6 fixed
function through IDirect3DDevice2 (ContextCreate interface 2), colour
keys, alpha palettes.

- **Paletted textures**: `FF8Config.exe` tests "8-bit Paletted
  Textures" and says Pass only when the HAL lists P8. The movies play
  through R5G6B5 textures. The title menu draws four P8 textures of
  256x256, 256x128 and 128x256 with `DDPCAPS_ALPHA` palettes (flags
  0x2381, entries with alpha 0xfe), and keys index 0, whose colour 24
  other entries share (logged once, as an RGB key would also take them).
  Without P8 the same textures are A4R4G4B4 and R5G6B5. The menu then
  looks the same but for up to 24 levels a channel on 8887 pixels at
  the banner's and the text's edges (captures with `PalTextures` 1 and
  0, the VM, the 8800 GT, 2026-12-21).
- **Input**: the title menu takes keys only through rcinput's VxD path
  (`rcremote keydown --vxd up`, held 0.3 s, then `keyup`), and that
  moves its cursor once. After it neither the Select key its
  `ff8input.cfg` names (D) nor F, S, C, Space, Enter or the arrows
  change the menu, so no field or battle scene is reached in the VM
  (2026-12-21).

### Forsaken demo

Acclaim, 1998 (`ForsakenHW.exe`, started by its launcher's "Generic 3d
Accelerator"). **Needs**: DX5 fixed function (ContextCreate interface
0, the pre-DX7 states of `legacy.c`), colour keys. It takes no P8
textures when the HAL lists them: the intro, the menus and the Volcano
level send no palette token (the VM, the 8800 GT, 2026-12-21). The
demo ships as a 7-Zip archive and is unpacked inside the guest.

### Grand Theft Auto III

**Needs**: DX8 fixed function, 1024x768x32 on the test PC (the owner's
log, 2026-12-17). The game is not run in the VM.

#### Buildings, people and cars white (ours, fixed)

In the city the game holds more than 1024 textures at once (texture
handles up to 1499 in the log). The HAL had 1024 texture records, each
with its own TIC entry for as long as the texture lived (the table has
2048, [hw/3d.md](hw/3d.md) "Sampler state and caches"). Every texture
past them came back from its first bind as "create failed (levels or
format)", 28 times in one drive, and drew white. The HAL's TIC entries
and the textures' GPU copies are caches now (`hal32/design.md` 18
"Textures"). `d3d8test textures` draws 3000 textures: before the
change 1976 cells of 3000 were white.

#### "Trails": one or two frames a second (ours, fixed)

With the display option "Trails" on, the game blends the frames before
over the scene. When play starts it makes a 1024x1024 A8R8G8B8 texture
in video memory and its twin in system memory, and the frame rate falls
from 59.9 to 4.7 and then 2.4 a second (the owner's log). What it does
each frame is not traced: the textures and the rate fit a read of the
1024x768 back buffer into the system-memory twin and an UpdateTexture.
A Lock of the back buffer handed out VRAM, which the CPU reads through
BAR1 one bus read at a time ([hw/basics.md](hw/basics.md) "MMIO
quirks"). A render target's Lock goes through a copy in system memory
now (`hal32/design.md` 5 "Surfaces and video memory"). `d3d8test
trails` does the same each frame at 1024x768x32, vsync off (the VM, a
GTS 250, 2026-12-18):

| Lock of the back buffer | Before | Now |
| --- | --- | --- |
| READONLY | 1.4 fps, 692 ms a frame for the lock and the read | 184.6 to 190.8 fps, 3.4 to 3.5 ms |
| writable | 1.1 fps, 855 ms | 152.5 fps, 3.8 ms |

#### Earlier pictures before the menu (ours, fixed)

After the opening video and while it loads, the game presents
flip-chain buffers it has not drawn into. The test PC showed the quit
screen of the game's last run with rectangles of the desktop in it:
the second buffer of a 1024x768x32 chain lies in the rows below a
1024x768x32 desktop, where nv50.drv keeps its SaveScreenBitmap copies. A new chain is
black now ([hal32/design.md](../hal32/design.md) 7, "A new flip chain
is black", `d3d8test stale`). On the test PC the screen stays black
there now.

#### On the test PC with the fixes

The game drives through the city with every texture, and with "Trails"
on it holds its vsync limit: 59.9 frames a second in every ten-second
stretch of a session's log, with the HAL's line "Lock of a 1024x768
render target ... through a copy in system memory (3072 KB)" (a
GeForce GTS 250, 2026-12-18).

### Homeworld (the downloadable demo, DLD_05.1)

Relic, 1999. It starts on its own software renderer at 640x480x16. Its
Options, Video page offers "(GL) Default OpenGL" and "(D3D) Primary
Display", and its menus take the mouse only through rcinput's VxD path
(`rcremote rmove --vxd` in small steps, then `down --vxd` and
`up --vxd`). **Needs** with OpenGL: GL 1.1, format 3 (R5G6B5, depth 16)
at 800x600x16.

- **Paletted textures**: its code names `GL_EXT_paletted_texture`,
  `GL_EXT_shared_texture_palette` and `glColorTableEXT`, and `/nopal`
  turns them off. With the ICD it makes no colour index texture: the
  context ends with no conversion count, and the training mission's
  first frame looks the same with `PalTextures` 1 and 0 (the VM, the
  8800 GT, 2026-12-21).
- **GL errors** (the game's, not looked into): one `glTexImage2D`
  `GL_INVALID_ENUM`, one `glTexEnvi(GL_TEXTURE_ENV, 0)` and one
  `glPopMatrix` `GL_STACK_UNDERFLOW` on the projection matrix. The
  pictures show no fault.

### Incoming demo

Rage, 1998, from the self-extracting `INCOMING.EXE`. **Needs**: DX5
fixed function (ContextCreate interface 1), colour keys. Its menus take
keys only through rcinput's VxD path.

- **Paletted textures**: with P8 listed it makes its 128x64 textures P8
  with palettes of flags 0x381 and keys index 0, whose colour one other
  entry shares. Without P8 the same textures are R5G6B5. The main menu
  looks alike both ways. The scene behind it moves, so the two captures
  differ there (the VM, the 8800 GT, 2026-12-21).

### Kingpin: Life of Crime demo

Xatrix, 1999, the Quake 2 engine with its own `ref_gl.dll`. **Needs**:
as [Quake 2](#quake-2).

- **Paletted textures** follow its `gl_ext_palettedtexture`, which is 0
  in the demo. With `+set gl_ext_palettedtexture 1` it logs "using
  GL_EXT_shared_texture_palette" and the context converts 51 to 56
  colour index chains (1058 to 1282 K texels). The first level's
  opening scene then shows the coarser colours of its 8-bit palette on
  the walls and the crates, as the game intends. With 0 it logs
  "ignoring GL_EXT_shared_texture_palette" and draws its textures in
  true colour (`+map sr1` captures, the VM, the 8800 GT, 2026-12-21).

### Max Payne (v1.05)

**Needs**: DX8 fixed function. Its renderer is
`e2driver/e2_d3d8_driver_mfc.dll`, with no OpenGL path ([OpenGL in the
games directory](#opengl-in-the-games-directory)). The launcher offers
"D3D Hardware T&L". The main menu over its animated 3D background, New
Game and the in-engine intro look right in fbdump frames, also with
forced 4x antialiasing and with the advertised multisample types (the
VM, 2026-11-07 and 2026-11-10). On the 8800 GT the launcher lists the
card, and menu and play are right (the VM, 2026-12-12).

### Max Payne 2 (v1.01)

German version. **Needs**: the DX8-level device, vs 1.1 and ps 1.1 when
offered. Whether it calls d3d8.dll or d3d9.dll is not recorded
(runtime.md §8): its renderer names `d3d8.dll`, its executable and
`SysInfo.dll` name `d3d9.dll`, and nothing names OpenGL.

With fixed function only, the menus, the graphic-novel intro, the
in-engine cutscene and the first level are right on D3D hardware T&L.
With vertex and pixel shaders offered, the game creates and uses its
shaders (all compile), and the cutscene with its blur and the hospital
level are right in fbdump frames (the VM, 2026-11-07). The 8800 GT
plays it with its shaders (the VM, 2026-12-12).

Its logo videos are textures given a new picture every frame and drawn
with the depth test on (LESSEQUAL, depth writes on). The game clears
only the colour, never its Z buffer. The HAL gives a new Z buffer depth
1.0 for that reason ([hal32/design.md](../hal32/design.md) 14, "A new
Z buffer"). Without it the videos show black bands and dots wherever
earlier programs left their data in video memory.

### Motorhead

Gremlin, 1998, patch p3.1. **Needs**: DX5 (ContextCreate interface 1),
fixed function, and a 16-bit Z buffer it reads back every frame. It runs
with every light effect, at 142 fps at 1600x1200 with vsync off (the
VM, 2026-11-13).

- **Options** live in `Game\MotorHead.CFG`, read at start and written
  when the game quits through its menus. A resolution the driver lacks
  makes it say "Display mode not available".
- **Quitting**: through its menus (Esc, Quit to menu, Esc, Yes) or on
  WM_CLOSE. Terminated in its 8-bit main menu, DDHELP is gone right after
  it (six times of six, why is not known), and the desktop stays at
  640x480x8 with the game's palette until the next mode set (runtime.md
  §2). Terminated at a 16-bit screen of its intro, DDHELP cleans up.
- **Its menus read DirectInput** and swallow a key during their
  transition animations.

#### "Crashed the VM on load" (ours, fixed)

The quick race's mode set was followed by a process that died inside
ContextCreate while DirectDraw's lock was held, so the desktop never
repainted. The HAL's branch for `dwhContext < 3` took the structure the
runtime passes for the older interfaces. The runtime fills the DX7
structure for any interface (runtime.md §5), and the HAL reads it so.
The game names stage 0's texture with `D3DRENDERSTATE_TEXTUREHANDLE`
carrying CreateSurfaceEx handles.

#### The lights: it reads its Z buffer back every frame (ours, fixed)

Without its Z lock the game drew no lens flare and no tail-light glows.
A frame, from a per-draw trace at 1024x768x32: the sky with ZFUNC
ALWAYS (**the game never clears Z**), the horizon tint, the track and
cars, then **a Lock of the Z buffer** (the lens-flare visibility test
reads the depth at each light's screen position). Then a group of
render states set without a draw that leaves ZBIAS 16, SRCBLEND and
DESTBLEND ONE for every draw after it, the next frame's sky too. Then
the shadow (ZERO/SRCALPHA), the 20 quads of the flare star, its
hexagons and the tail-light glows (ONE/ONE, ZENABLE on at z 0.0, nothing
drawn with the lock refused), and the HUD. A 16-bit Z buffer gets a
linear R16 twin that Lock returns (`hal32/design.md` 14).

#### 1600x1200: the lock's cost (ours, reduced)

The game locks its Z buffer once a frame (DDLOCK_WAIT, writable) for
9-90 us without a rectangle, and changed the buffer in none of about
2000 writable locks. The first four locks of a race are write-only and
fill the whole buffer. Time Attack on NeoCity, the car on the start
line, vsync off (the VM, 2026-11-13):

| Build | 1600x1200 | The lock | 1024x768 |
| --- | --- | --- | --- |
| the first twin: wait, M2MF copy, CPU conversion, copy back | 68.5 fps | 10.4 ms | 162 fps |
| banded, only changed bands copied back | 127 fps | 4.96 ms | 256 fps |
| the card converts the depth to 16 bits inside the lock | **142.0-142.5 fps** | 4.06-4.08 ms | 273.5-277 fps |
| the lock refused (no lights) | 280 fps | none | |

The stutter seen at 1600x1200 was 68 fps with vsync off on a 60 Hz
screen, one frame in eight never shown. With vsync on it holds 60 fps.
The rest of the lock's cost is the wait for the frame's draws, the
conversion and the copy, which PGRAPH runs one after the other, and the
write-back's comparison (0.7 ms of CPU a frame,
[open-points.md](open-points.md)). These figures are a Z32_FLOAT
buffer's. The game's buffer is now the scaled 24-bit one
(`hal32/design.md` 14, "The 24-bit buffer"), whose lock the CPU
converts, and its rate on it is not measured.

#### The shadow over the car's front (ours, fixed)

In the start sequence of a quick race the front of the player's car
looked translucent and dark, with its shadow on it (the test PC, the
8800 GT, 2026-12-13). The state group above leaves ZBIAS 16 for the
shadow, 3 by 3 black ZERO/SRCALPHA quads on the ground. The HAL's ZBIAS
was a polygon offset with a slope factor -n beside its units of -n
steps of the Z format, and the ground seen at a grazing angle has a
steep depth slope. In the view from ahead the offset (about 3e-3) was
several times the depth range of the whole car (z 0.98757 to 0.98840),
so the shadow lay over it. In a pre-DX7 context ZBIAS is n steps of the
Z format and nothing else, while DX7 and DX8 contexts keep the slope
factor (`hal32/design.md` section 14, `d3d/zbias.h`). d3dtest draws the
case through the DX6 and DX5 interfaces. With it the car's front is
whole and the shadow lies on the road (capture frames, 2026-12-13).

### The Neverhood

DreamWorks, 1996. **Needs**: DirectDraw, 640x480x8. It plays on the
test PC (2026-12-14).

### Quake 2

Versions 3.14 and 3.20, the renderer `ref_gl.dll` (or `ref_soft.dll`).
**Needs**: GL 1.1 and `WGL_EXT_swap_control`, `GL_EXT_point_parameters`
for its particles (optional).
**"VirtualAlloc commit
failed"** at its start means Windows' virtual memory is off: Windows 98
counts every committed allocation against RAM plus the swap file (the
test PC, the 8800 GT, 2026-12-13).

#### What it asks for

It binds GL by name (`gl_driver` "opengl32") and looks for, each
optional, `GL_SGIS_multitexture` (the old SGIS name, not ARB),
`GL_EXT_point_parameters`, `GL_EXT_paletted_texture` with
`GL_EXT_shared_texture_palette`, `WGL_EXT_swap_control`,
`WGL_EXT_gamma_control` and the NVIDIA gamma pair (`glstrings.py`,
2026-11-15). `3dfxgl.dll` and `pvrgl.dll` beside it are MiniGL drivers,
used only when `gl_driver` names them. Timedemos: `demo1`, `demo2`.

#### In the reference VM

It takes `WGL_EXT_swap_control` and none of the others, also with the
array extensions reported: 3.14 asks for multitexture only by the SGIS
name and for no locked arrays. It draws every polygon in immediate mode.

- **Frame rates**, `timedemo 1` with `demo1.dm2` (689 frames, the load
  included), full screen 1024x768, vsync off: **378.8 to 380.0 fps** at
  GL 1.4.0 (a GTS 250, 2026-11-27), **472.6 and 472.9** on the 8800 GT
  (2026-12-12). The installed `gl_swapinterval 1` gives 60 fps.
- **Paletted textures**: with `PalTextures` = 1, the default (`gl/design.md` 8), it
  says "...using GL_EXT_shared_texture_palette" and uploads its solid
  textures and its sky as `GL_COLOR_INDEX8_EXT` through one shared
  `GL_RGB` table. `timedemo 1` with `gl_ext_palettedtexture` 1 and 0 in
  turn, three runs each: 435.8, 447.7 and 470.3 fps against 471.3,
  452.7 and 458.4 (2.1 % lower on average, the 3.14 executable with its
  CD image, the 8800 GT, 2026-12-21). `gl_ext_palettedtexture` is
  archived: put `config.cfg` back after an A/B run.
- **Modes**: its mode list is its own (`gl_mode` 5, 7 and 8 are modes
  the display lacks). 22 switches by `vid_fullscreen` leave the timedemo
  unchanged. Alt+Tab minimises its window and leaves the display's mode.
- **16 bpp**: on a 16-bpp desktop it gets format 1 (R5G6B5, depth 24,
  stencil 8), the picture right. **Its window dragged** by the title bar
  follows the pointer with the game drawing all the way (captures,
  2026-12-03).

#### Cinematics

The startup's `idlog.cin` and a new game's `ntro.cin` (`baseq2\video`,
from the CD or a full install) are 8-bit frames. `ref_gl` makes each
frame a 256 x 256 image of internal format 3 on the default texture
object (name 0), whose minification filter is still the mipmap filter of
`gl_texturemode`. Then it sets both filters to `GL_LINEAR` and draws one
quad under `GL_REPLACE` with the alpha test on (`Draw_StretchRaw`,
without `GL_EXT_shared_texture_palette`, which the driver reports unless
`PalTextures` is 0). The scene `deftex/cinematic` draws that
sequence.

In the reference VM both play, with 3.14 and with the 3.20 executable
and renderer, full screen and in a window, and under forced FSAA 4x with
transparency antialiasing and forced 16x anisotropy (2026-12-17). The
VM's copy has no `video` folder: copy the two files in for a test.
`+demomap ntro.cin` plays one, 3.14's `map` asks for the CD.

#### Water polygons too bright (ours, fixed)

Quake 2 draws everything under `glShadeModel(GL_FLAT)`, its translucent
water as triangle fans with `GL_MODULATE` and one `glColor4f`. SHADE_MODEL
FLAT holds the provoking vertex's c / w, and the pixel program's
perspective read made c w_pixel / w_vertex of it ([hw/3d.md](hw/3d.md)):
fans came out brighter or darker by where their provoking vertex lay
(`map mine1`: the slime at the spawn in two bright wedges). The pixel
programs take flat colours as flat inputs (`ffps_key.flat`).

#### At GL 1.4.0

It runs at every GL level as at GL 1.1, with no stub or new GL error,
and asks for nothing of S3TC. At 1.4.0 it takes `glPointParameterfEXT`
and `glPointParameterfvEXT`: **the particles are round, smoothed points
whose size falls with distance**, and with `gl_ext_pointparameters 0`
textured triangles, at the same frame rate (2026-11-27).

### Quake III Arena (1.11 and 1.32)

"Q3 1.11" (`quake3.exe`, the renderer linked in, linked 1999-11-24)
and the 1.32 point release (linked 2002-10-07). **Needs**: GL 1.1, and optionally `GL_ARB_multitexture`,
`GL_EXT_compiled_vertex_array` and `GL_EXT_texture_env_add`. 1.11
compresses its textures
through `GL_S3_s3tc` by default ([S3TC](#s3tc-in-the-opengl-programs)).

#### What it asks for

Both versions look for `GL_ARB_multitexture`,
`GL_EXT_compiled_vertex_array`, `GL_EXT_texture_env_add`, `GL_S3_s3tc`,
`WGL_EXT_swap_control` and `WGL_3DFX_gamma_control`, each optional
(`glstrings.py`, 2026-11-15). 1.32 binds all 336 GL 1.1 entries and
`glActiveTextureARB`, `glClientActiveTextureARB`,
`glMultiTexCoord2fARB`, `glLockArraysEXT`, `glUnlockArraysEXT`.
`GLW_ChoosePFD( 32, 24, 8 )` scans the formats itself and picks format
1. 1.11 copies `GL_EXTENSIONS` into 1024 bytes. Timedemos: 1.11's
`demo001`, `demo002`, 1.32's paks add `four` (1.32 plays the first of
`four.dm_66`, 67, 68 it finds).

#### Quake III Arena 1.11 and 1.32 in the VM

Full screen 1024x768x32, vsync off. **Quake III archives every setting
it is given in `q3config.cfg` at exit**, so every run starts from the
game's original 38-byte `q3config.cfg` put back first.

**Frame rates by setting** (`timedemo 1`, a GTS 250, GL 1.1, 2026-11-16,
runs within 1 %), 1.11's `demo001` (1346 frames) / 1.32's `demo four`
(1260 frames): defaults 235.7-237.2 / 232.6-234.9,
`r_ext_multitexture 0` 206.6 / 208.6, `r_ext_compiled_vertex_array 0`
138.5 / 131.7, `r_primitives 1` 138.5 / 132.8, `r_primitives 3`
(immediate mode) 141.7 / 138.1, `cg_shadows 2` (stencil shadow volumes)
113.5 / 115.4, `r_flares 1` 236.2 / 232.7. The strip variants send each
strip with its own `glBegin`/`glEnd`. The defaults later: 320.3 and
319.9 fps for `demo four` at GL 1.4.0 (2026-11-27), 375.0 and 376.5 on
the 8800 GT (2026-12-12), 383.7 on the test PC's present board
(2026-12-08).

**What Quake III calls that was not there**: nothing. `glCallList` is
reached only by a surface type no shipped map has.
`glReadPixels(GL_DEPTH_COMPONENT)` for the flares is never made (id's
1.32 source has `RB_SurfaceFlare`'s body under `#if 0`).
`glReadPixels(GL_STENCIL_INDEX)` comes only with the developer setting
`r_measureOverdraw 1`, which the ICD reads back through system memory
(`gl/design.md` sections 3 and 11).

**`r_primitives 3` drew the multitextured world dark: Quake III's
bug.** Its immediate path (`tr_shade.c` R_ArrayElementDiscrete) calls
`glMultiTexCoord2fARB(0, ...)` and `(1, ...)` with the unit's number
instead of `GL_TEXTURE0_ARB`/`GL_TEXTURE1_ARB`. Mesa takes any target's
low three bits without an error. gl/ takes 0 and 1 as the units and logs
it once, and the scene `compat/unit-numbers` holds it.

**Pictures**: on q3dm0 the mirror shows the room reversed, and the
portal shows the distant room up close and fades to grey from further
away, as its shader asks, with every setting above.

#### At GL 1.4.0

Both versions run at every GL level as at GL 1.1, take no 1.4 name and
print the extension string whole. With S3TC, the multisample formats,
forced FSAA and transparency antialiasing:
[S3TC](#s3tc-in-the-opengl-programs),
[multisample formats](#multisample-pixel-formats-in-the-opengl-programs),
[forced FSAA](#forced-fsaa-in-the-opengl-games),
[transparency antialiasing](#transparency-antialiasing).

### Return to Castle Wolfenstein 1.0

Unpatched: `WolfSP.exe` ("Wolf 1.0.0", single player) and
`WolfMP.exe` ("Wolf 1.0", multiplayer), the renderer linked in, linked
2001-11-13. **Needs**: as Quake III, and `GL_NV_fog_distance` with its
cvar on. It has no demo (the multiplayer `checkpoint` comes with a
patch), so its only reading is `cg_drawFPS`.

#### What it asks for

Read from the files (2026-11-15) and in the 1.41 source.

- **Driver**: `r_glDriver` "opengl32". Before it the game tries
  `Glide3X` and `Glide2X`. If one loads, it loads `gl/openglv5.dll` or
  `gl/openglv3.dll` (Metabyte's WickedGL drivers for 3dfx Voodoo5 and
  Voodoo3) and makes that the driver unless `r_glIgnoreWicked3D` is 1. A
  Glide wrapper installed beside the driver therefore takes the game
  away from the ICD.
- **Pixel format**: GDI's `DescribePixelFormat` and `SetPixelFormat`,
  not `ChoosePixelFormat` (the engine scores the formats itself).
- **Extensions**: as Quake III's with `GL_EXT_texture_compression_s3tc`
  instead of `GL_S3_s3tc`, and in the single player also
  `GL_ATI_pn_triangles`, `GL_EXT_texture_filter_anisotropic` and
  `GL_NV_fog_distance`. The ICD lacks only PN triangles and 3dfx gamma.
- **What it does with them**: `GL_EXT_texture_filter_anisotropic` is
  found and ignored ("always ignored. unsupported."), so only the
  driver's forced level reaches its textures. `GL_NV_fog_distance` with
  `r_ext_NV_fog_dist` 1 sets `GL_FOG_DISTANCE_MODE_NV` (default
  `GL_EYE_RADIAL_NV`). The maps' fog hint is `GL_DONT_CARE`.
- **Hardware table**: the lower-cased renderer string is compared with
  a list of chips of its time. "geforce", "quadro" and "radeon" set
  `r_highQualityVideo` 1, "matrox" turns the extensions off. The ICD's
  renderer strings (`gl/caps.c`) hold "geforce" and none of the others.
- **The installed `wolfconfig.cfg`** has compression, fog distance and
  anisotropy off (the game writes 0 when an extension is missing) and
  `r_ignorehwgamma` 1 (no gamma ramp).

#### Return to Castle Wolfenstein 1.0 in the VM

Full screen 1024x768x32, vsync off (a GTS 250, 2026-11-16). The game
archives every setting in `wolfconfig.cfg` at exit, as Quake III does.
It picks format 1 (32-bit colour, depth 24, stencil 8) and uses
`GL_EXT_texture_env_add`, `WGL_EXT_swap_control`, `GL_ARB_multitexture`
and `GL_EXT_compiled_vertex_array`. With `+set r_ext_NV_fog_dist 1` it
says "Fog Mode: GL_EYE_RADIAL_NV", and village1's fog is a little
thicker toward the picture's edges. The intro, the briefings, escape1,
village1 and the multiplayer's `mp_beach` run, and escape1's cell door
shows 142 to 160 fps with `com_maxfps 0`.

**The intro's letterbox bars showed noise (ours, fixed).** The game
draws the bars with depth test `GL_LEQUAL` at window depth 0 on a depth
buffer nothing has cleared yet, which GL leaves undefined. With the
integer depth buffers of its time every stored depth lies in [0, 1] and
the bars pass. gl/'s depth buffer is Z32_FLOAT, and stale VRAM holds
negative depths and NaNs. gl/ clears a drawable's new buffers once
before their first use (colour 0, depth 1, stencil 0, `gl-gpu
basic/fresh`).

#### Bodies, cages and the skeleton "untextured" in escape1 (ours, fixed)

A model inside escape1's fog volume is drawn with locked arrays, then
RB_FogPass fills the colour array just drawn from with the fog's colour,
calls `glColorPointer` with the same address and blends the fog over
the model. gl/ kept the locked copy while the pointer stayed the same,
so the fog pass drew with the lighting's colours: a pale skin over the
models. A gl*Pointer call or glEnable/DisableClientState drops a locked
array's copy (`gl/arrays.c`). Quake III's fogged models take the same
path.

#### At GL 1.4.0

The single player runs at every GL level as at GL 1.1. At 1.4.0 its
Options, System, Driver info lists every name of the string (44 lines
of its 64), and escape1 loads in 3.42 s, the first load of a boot. With
S3TC and the multisample formats: [S3TC](#s3tc-in-the-opengl-programs),
[multisample formats](#multisample-pixel-formats-in-the-opengl-programs).
On the test PC: [The bare-metal runs](#the-bare-metal-runs-on-the-test-pc).

### Sega Bass Fishing

Activision Value, 1999. **Needs**: DX6 fixed function
with hardware T&L and flat shading. The attract loop, the menu, the lure
selection and the fishing are right, the water judged by eye (the VM,
2026-11-17).

- **What it does** (a per-call DrawPrimitives2 trace, 2026-11-13):
  IDirect3DDevice3 with ContextCreate interface 3 (runtime.md §5),
  640x480x16, a 16-bit Z buffer never locked. The 2D layers are
  D3DTLVERTEX (FVF 0x1c4). The 3D scenes are **FVF 0x112 (XYZ | NORMAL |
  TEX1, untransformed)** with SETTRANSFORM (the far plane at infinity),
  one directional light and SETMATERIAL, so the hardware transforms and
  clips (w down to -9282 in a strip). TRIANGLESTRIP almost everywhere,
  fog with FOGTABLEMODE NONE, stage 0 MODULATE(texture, diffuse), and
  **SHADEMODE FLAT on most textured draws**.
- **"Polygons all over the place" (ours, fixed)**: every FLAT-shaded
  textured triangle came out in one texel's colour. The backend put the
  pixel program's colour inputs where the program first read them (the
  texture coordinate first with MODULATE(texture, diffuse)), and
  SHADE_MODEL FLAT flattened the interpolants at that slot.
- **The water brighter and darker by triangle (ours, fixed)**: the lit
  water strips are FLAT, and the flat colour's perspective read made
  each triangle brighter or darker, as with
  [Quake 2's water](#water-polygons-too-bright-ours-fixed). The HAL's
  pixel programs take flat colour inputs (`ffps_key.flat`, `ps_flat`
  behind a pixel shader), and d3dtest "flat shading, a different rhw at
  each vertex" holds it. A white wedge under the boat went with it.

### Star Wars: Shadows of the Empire

LucasArts, 1997, the full game. **Needs**: what the demo below needs, and table fog by w.

- **No fog in the distance (ours, fixed)**: the level "Escape from
  Echo Base" draws its fog as table fog, FOGTABLEMODE LINEAR from 16 to
  165, colour 96c8ff (the HAL's log, the test PC, the GTS 250,
  2026-12-14). The game transforms its vertices itself: rhw is 1 / the
  view depth, and its execute buffers hold only STATERENDER,
  PROCESSVERTICES (COPY), TRIANGLE and EXIT, no projection (the demo's
  code). The HAL fogged such vertices by z, which runs from 0 to 1 and
  never reaches 16, so nothing was fogged. A DX3 context now fogs them
  by w ([hal32/design.md](../hal32/design.md) 24, "Table fog of
  execute buffers"), and `d3dtest legacy` L1 draws the game's values
  right.
- **Where it fogs**: the engine fogs a material when the dialog's
  "Enable Fog" is ticked and the level sets a fog range, and sends
  FOGENABLE, FOGCOLOR, FOGTABLEMODE, FOGTABLESTART and FOGTABLEEND
  together before such triangles (the demo's code).
- **The light blue line at the top and left (the game's own)**: the
  game draws its picture from 0.5 to 640.5, half a pixel off the pixel
  grid. Row 0 and column 0 are never covered and keep the colour the
  buffer was filled with. 0.11.0 shows the same line.

### Star Wars: Shadows of the Empire demo

LucasArts, 1997, the Battle of Hoth level. `shadows.exe`
opens its own dialog (Direct3D HAL, 640x480x16), and its Play starts the
game. **Needs**: Direct3D execute buffers (ContextCreate interface 0)
and a Z buffer cleared through a Lock every frame. It plays the whole
level with everything drawn at 58 to 60 fps (the VM and the test PC,
2026-12-06, the 8800 GT in the VM, 2026-12-12).

- **Every execute buffer ends in EXIT**, at instruction offsets up to
  16660, and it clears its Z buffer through a write-only Lock and sends
  no CLEAR. The runtime takes an instruction back from the HAL only at
  an offset counted from the command surface's start, and only a 16-bit
  Z buffer can be locked, so the HAL counts so and offers 16-bit Z alone
  in the device description ([hal32/design.md](../hal32/design.md) 14
  and 24, `d3dtest legacy` L1).
- **The font**: each glyph is a 6x12 quad at integer positions with its
  texel corners on pixel centres, drawn with NEAREST nine times. The card
  took the texel left of or above D3D's at most such centres, so glyphs
  lost or doubled a column ("Difficulty \etting: Fasy"). With the HAL's
  nudge for pre-DX7 contexts ([hal32/design.md](../hal32/design.md) 16
  "The nudge of pre-DX7 contexts") the select screen matches a
  simulation of D3D's arithmetic to within one pixel of 799 (GDI
  screenshots, the test PC, the 8800 GT, 2026-12-13). The RGB device is
  no reference: it lacks the alpha test NOTEQUAL the demo asks for.
- **No fog**: the level draws no Direct3D fog although its `Fog` setting
  is `TRUE`: it sets no fog range (the full game above, "Where it
  fogs"). It is no table fog test.
- With vsync off the level screen tears into dark bands while the game
  redraws it. The machine test says "Unable to load level 4" (a level
  the demo lacks).

### System Shock 2 demo

Irrational and Looking Glass, 1999 (`shock2.exe`, "System Shock 2
Final 1.07"), installed to `C:\Sshock2 Demo`. Its installer offers the
Intel codec, which is declined. **Needs**: as the Thief demo
(ContextCreate interface 2). Its menus take the mouse through
rcinput's VxD path. It takes no P8 textures when the HAL lists them:
the menus, the intro movie and the training level's start send no
palette token (the VM, the 8800 GT, 2026-12-21).

### Thief: The Dark Project demo

Looking Glass, the build of 1998-11-27. **Needs**: DX6 fixed function (IDirect3DDevice3,
ContextCreate interface 2, a 16-bit Z buffer). Its main menu runs at
640x480x16 on the test PC (2026-12-05), and New Game, Skip Training,
the briefing and the loadout lead to Lord Bafford's Manor in the VM
(2026-12-06). It draws no fog in 3.2 million draw tokens: `thiefd.exe`
names no fog setting, and its two missions carry no fog chunk. It is no
table fog test. It takes no P8 textures when the HAL lists them: the
training mission sends no palette token (the VM, the 8800 GT,
2026-12-21).

### Thief II: The Metal Age demo

Looking Glass, 2000, installed to `C:\Program Files\thf2demo`.
**Needs**: as the Thief demo (ContextCreate interface 2). Its menus
take the mouse through rcinput's VxD path (`click --vxd`). It takes no
P8 textures when the HAL lists them: its menus and the first mission,
"The Unwelcome Guest", send no palette token (the VM, the 8800 GT,
2026-12-21).

### Unreal Special Edition demo

The 1998 demo of Unreal, engine build 205. It runs on the test PC with
the GeForce GTS 250 (2026-12-21). **Needs**: DirectDraw.

- **Renderers**: the build has only `SoftDrv.SoftwareRenderDevice`,
  Glide and PowerVR SGL, no Direct3D and no OpenGL. It runs with
  `GameRenderDevice=SoftDrv.SoftwareRenderDevice`, so the game draws
  every pixel itself and the driver only shows its DirectDraw picture.
- **The fires of the intro flight** show a black dither pattern. The
  likely source is the software renderer's stipple translucency,
  `FastTranslucency=True` in its settings (not verified).
- **Below 10 fps at some spots**: the second saved game's shattered
  screen, and weapon impacts on walls. In the same session the game's
  log fills with "Indefinite ScreenY triangle coordinate error", 142300
  lines and 7 MB. Whether the slow spots coincide with these lines is
  not verified.
- **Through Glide** with dgVoodoo 1.50 Beta2
  (https://github.com/dege-diosg/dgVoodoo, LGPL 2.1), its `GLIDE2X.DLL`
  in the game's `System` folder and
  `GameRenderDevice=GlideDrv.GlideRenderDevice`: the game finds "Glide
  2.43", and the wrapper draws through one DX7 context (ContextCreate
  interface 3) on a 1024x768x16 flip chain of three buffers, 60 flips a
  second with vsync. It looks right, the fires and the slow spots
  included, with no error line in the driver's log and none of the
  software renderer's log lines (the test PC, played by hand,
  2026-12-21). The wrapper keeps its settings inside its DLL and
  refuses forced antialiasing, since Glide programs lock the frame
  buffer.
- **The exit through Glide ends in "illegal operation"**: a fault in
  KERNEL32.DLL at 0187:bff88396 after the game's log says "Shutting down
  Glide...", with EAX c00309c0 and ESI and EBX inside WinDrv.dll's data
  (10a0b1e0, 10a0b208: the game's own window code, image base
  10a00000). Before it the wrapper destroys its flip chain and the
  desktop's mode comes back, both without an error line. Its D3D context
  is still open then, and the HAL's cleanup at the process's end frees
  it. The HAL's exception guard catches nothing. Whose fault it is, is
  open ([open-points.md](open-points.md)).

### Unreal Tournament (GOTY)

The engine 436 (`UNREALTOURNAMENT.log`: compiled 2000-10-24). It runs with both renderers.

#### Direct3D

**Needs**: Direct3D fixed function. The installed renderer (D3DDrv,
the DX6/7 interface) plays by hand without a defect seen and without a
driver change (the VM, 2026-11-07).
The intro fly-by's second loop with `timedemo 1` at 1024x768x32 runs at
229.8 and 218.5 fps (a GTS 250, the VM, 2026-11-16), 234.6 and 235.8 on
the 8800 GT (the VM, 2026-12-12).

#### Unreal Tournament 436: the OpenGL renderer

`System/OpenGlDrv.dll` (126976 bytes, linked 2002-09-07, "OpenGL
renderer built: VOGEL FIXME") is Daniel Vogel's later renderer, not
432's. It binds `OpenGL32.dll`, GDI's pixel-format functions and the
wgl functions by name (no `wglSwapIntervalEXT`), all 336 GL 1.1 entries,
the multitexture, CVA, compressed, secondary-colour and paletted
entries. It looks for 13 extensions, none of them required: multitexture,
CVA, the EXT and ARB combine modes and combine4, the secondary colour,
LOD bias and `GL_SGIS_texture_lod`, anisotropy, the two compression
names, `GL_EXT_bgra` and paletted textures (reported unless `PalTextures`
is 0, `gl/design.md` 8). "Missing function '%s' for
'%s' support" switches an extension off when one of its functions is
missing. Its switches (`UseMultiTexture`, `MaxTMUnits`, `UseS3TC`,
`UseVertexSpecular`, `MaxAnisotropy` and more) sit in its ini section.

#### Unreal Tournament 436 with its OpenGL renderer in the VM

The intro fly-by, a windowed start, switches between the window and
full screen and a botmatch on DM-Turbine run right, with multitexture
off and on, at 32 and 16 bpp (a GTS 250, the VM, 2026-11-16). With
nothing in its section (the installed ini) every switch of its own is
off, so it draws with **one texture unit**, the lightmap, fog and detail
texture in passes of their own. With `UseMultiTexture=True` it puts the
lightmap on unit 1. It gets format 1 for "32 bits" and format 3 for
`FullscreenColorBits=16`.

**Two things it takes from GL 1.2 without asking for an extension**
(found through the ICD's error lines, where the game's log only said
"OpenGL Error: GL_INVALID_ENUM"):

- `GL_TEXTURE_MAX_LEVEL` on textures whose chain ends before 1 x 1.
  Refused, every such texture was incomplete, and the city was drawn
  untextured. gl/ has `GL_SGIS_texture_lod` (scene group `texlod`).
- `GL_CLAMP_TO_EDGE` on a 256 x 1 alpha texture that fades detail
  textures out by distance. gl/ reports `GL_EXT_texture_edge_clamp`
  (scene `edge/clamp`).

**The texture environments it sets** (numbers as
`shader/frontend/keys.h`):

| Units | Environment | Stage operations | Used for |
| --- | --- | --- | --- |
| 1 | `GL_MODULATE` | MODULATE(texture, current) | every surface, the passes of single texturing |
| 1 | `GL_COMBINE`: `GL_INTERPOLATE` of texture and primary colour by the primary colour's alpha, alpha `GL_REPLACE` of the texture | LERP(arg0 diffuse alpha, texture, diffuse), alpha SELECTARG1(texture) | detail textures without multitexture |
| 2 | unit 0 `GL_MODULATE`, unit 1 `GL_COMBINE`: `GL_MODULATE` of texture and previous with `GL_RGB_SCALE` 2 | MODULATE, MODULATE2X | a surface and its lightmap in one pass |
| 2 | unit 0 `GL_MODULATE` on the distance alpha texture, unit 1 the interpolation by the previous unit's alpha | SELECTARG2(current) with alpha MODULATE, LERP(arg0 current alpha, texture, diffuse) | detail textures faded by distance |

It draws no fog, no `GL_COMBINE4_NV` and no third unit: its one-pass fog
needs the fog map on a third unit. Four units are reported since GL
1.4.0, and whether it then takes the one-pass fog is not measured
([open-points.md](open-points.md)).

- **Contexts**: one at a time. A switch between the window and full
  screen deletes the context and creates a new one, so `wglShareLists`
  is not called in the game (`gltest share` covers it).
- **16 bpp**: the renderer sets no colour depth, and the game puts the
  desktop back to the registry's mode at its start. A 16-bpp run needs
  the desktop's registry mode at 16 bpp (`NVSET mode 1024x768x16`), and
  the drawable is then R5G6B5 with depth 16.
- **Frame rates**, the intro fly-by's second loop (`timedemo 1`,
  `CityIntro`), full screen 1024x768x32, five runs back to back: two
  units 188.7 and 191.4 fps, one unit 173.5, Direct3D 229.8 and 218.5.
  Without the read-back after each vertex copy one unit runs at 230 to
  234 ([OpenGL against
  Direct3D](#opengl-against-direct3d-where-the-time-goes)), on the 8800
  GT at 265.1 (2026-12-12). The loop takes 76 to 79 s with OpenGL and 64
  to 67 s with Direct3D, and why is not known
  ([open-points.md](open-points.md)).

#### The black flicker of lit surfaces in the fly-by (the game's own)

Whole lightmapped surfaces go dark for single frames, in bursts (16 of
4096 frames). An experiment build of nv50gl.dll read the frames back
and recorded what the renderer uploads: in every such frame the
lightmaps themselves are dark. The renderer re-sends each changed
lightmap whole with `glTexSubImage2D` once a frame (11 to 32 a frame),
and the dark frames' uploads are dim (frame 466: texture 247's mean of R
+ G + B at 28 between 239 and 196). The game computes the lightmaps on
the CPU, and the driver draws what it is given. Waits after every
upload, the locked arrays and the renderer's Z trick are ruled out.
With 0.12.0 on the test PC the fly-by shows no dark frames by eye
(2026-12-19). What changed is not measured.

#### At GL 1.4.0

The OpenGL renderer runs at every GL level as at GL 1.1. It asks for
twelve names (`GlLog` = 1): `glLockArraysEXT`, `glUnlockArraysEXT`, the
eight `glMultiTexCoord{1,2,3,4}f[v]ARB`, `glActiveTextureARB` and
`glClientActiveTextureARB`. With `UseS3TC=True` it adds the compressed
`ARB` entries, but the installed packages hold no DXT texture. At 1.4.0
it takes `GL_EXT_secondary_color`, and with `UseVertexSpecular` makes a
pixel program with the colour sum: in `DM-Fetid`'s green fog the rocket
launcher pickup looks alike with and without it (capture frames,
2026-11-28). It faults at start-up on a `GL_EXTENSIONS` of 1000 to 1023
bytes ([The `GL_EXTENSIONS` bound of the Unreal
engine](#the-gl_extensions-bound-of-the-unreal-engine)). The renderer
utglr 3.4: [The GL 1.4 test programs](#the-gl-14-test-programs).

### Unreal Tournament 2003 demo (v2206)

It runs with both renderers. The benchmark renders 2310 frames at a fixed step whatever
the frame rate.

#### Direct3D

**Needs**: DX8.1 fixed function (hardware T&L when vs 1.1 is offered),
ps 1.1, mipmapped cube maps in its formats ("CreateCubeTexture failed"
without them).

- **With vs 1.1 advertised it takes hardware T&L, not vertex shaders**:
  DX8 vertex declarations without code and the HAL's fixed-function
  vertex programs. It creates its own ps 1.1 pixel shaders (up to 73
  instructions). The program cache resets once ("after 160 programs").
  Without vertex shaders offered it uses software vertex processing.
- **Frame rates**: the fly-by on Antalus 249 to 250 fps, the botmatch
  with 12 bots 131 to 136 (a GTS 250, the VM, 2026-11-16), the fly-by
  296.0 to 296.4 on the 8800 GT (the VM, 2026-12-12). Once its log had
  `CPU Speed=25759.364695 MHz`, eight times the real clock, and that
  botmatch's figure is no frame rate. Matches play smoothly by hand
  (the test PC, 2026-12-14).
- **The desktop after it exits (ours, fixed)**: the demo destroys its
  window before it releases the device. Windows repaints the desktop
  into GDI's screen, which is the chain's back buffer after the demo's
  odd number of flips, and the runtime's release flips back to it
  (runtime.md §2). The demo's last two DrawPrimitives2 calls, never
  presented, were then copied out of the render target's shadow over
  the repainted desktop. nv50.drv counts its screen draws while a chain
  exists, and the HAL drops a shadow's draws that GDI has drawn over
  since (`hal32/design.md`, `d3d8test exit`). GDI drawing that goes to
  the DIB engine without BitBlt and ExtTextOut (a stretched wallpaper)
  is not counted.

#### Unreal Tournament 2003 demo 2206: the OpenGL renderer

`System/OpenGLDrv.dll`, linked 2003-02-17, a renderer to choose (the
OpenGL line is commented out in `Default.ini`). **Needs**: `GL_EXT_bgra`
and `glDrawRangeElements`, up to eight texture units
(`MaxTextureUnits=8`).

- **Names**: all 336 of GL 1.1, `glDrawRangeElements` (from
  `wglGetProcAddress`), the multitexture and compressed `ARB` entries,
  `wglAllocateMemoryNV`, and 18 extensions: `GL_EXT_bgra`, multitexture,
  the ARB combine and crossbar, combine4 and ATI's combine3, cube maps,
  LOD bias, the compression names and seven vertex-buffer names of three
  vendors (NV and Apple vertex array range, ATI object buffers).
- **What it requires**: "GL_EXT_bgra not supported - bailing out." The
  names are bound in groups, and `glDrawRangeElements` is in the bgra
  group, so a NULL answer for it makes the renderer bail out as if bgra
  were missing (inferred from the order of the strings). Optional with a
  warning: combine3/4, S3TC ("The OpenGL renderer relies on DXTC/S3TC
  support for good performance."), AGP memory for vertex array range.
- **What it draws with**: GL lighting, distance fog, projectors, cube
  maps, coordinate generation with the texture matrix, `SetZBias`,
  multipass fallbacks. **Not named**: vertex or fragment programs,
  `GL_ARB_vertex_buffer_object`, dot3, `GL_EXT_texture_env_combine`,
  compiled vertex arrays, anisotropy, swap control.

#### Unreal Tournament 2003 demo 2206 with its OpenGL renderer in the VM

The fly-by, the botmatch and a ten-minute botmatch run to their end on
Antalus, the picture is Direct3D's as far as screenshots show, and the
fly-by is right by eye at 1x and 4x (a GTS 250, the VM, 2026-11-16). It
gets format 1 ("C32 RGB888 Z24 S8"). No vertex-buffer extension is
offered, so it draws from client arrays with `glDrawRangeElements`
only. Per frame: 257 array draws in the fly-by and 322 in the botmatch,
2.4 and 3.6 MiB of vertices copied into the ring, the largest vertex
program 450 instructions (its lights), one `glFinish`.

**What it asked for that was missing**, each built with a host test and
a scene: `glEnable(GL_RESCALE_NORMAL)` without GL 1.2
(`GL_EXT_rescale_normal`, `light/rescale`) and `GL_TEXTURE_WRAP_R` on
its cube maps (taken and kept while `GL_ARB_texture_cube_map` is
reported, `cube/wrap-r`). Before them the game logged "OpenGL Error:
GL_INVALID_ENUM" once a frame.

**Frame rates**: the fly-by 199.4 to 201.8 fps, the botmatch 123.9 to
126.2, against Direct3D's 248.6 to 249.8 and 121.0 to 131.6 (the VM, a
GTS 250, 2026-11-16), the fly-by 261.8 on the 8800 GT (2026-12-12).
With S3TC the fly-by runs 4.6 % faster
([S3TC](#s3tc-in-the-opengl-programs)).

- **A batch goes to the GPU after the draw that fills 4096 words**
  (`gl_draw_done`). With a frame's commands handed over only at the swap
  or at a glFinish, the GPU drew the frame while the CPU waited for it,
  and the fly-by ran at 134 fps.
- **What is left against Direct3D** is the copy of every draw's vertices
  and indices, the rest of glFinish's wait and the swap's copy where
  Direct3D flips ([OpenGL against
  Direct3D](#opengl-against-direct3d-where-the-time-goes)).
  `GL_NV_vertex_array_range` is not offered ([roadmap.md](roadmap.md)).
- **Ten minutes** of the botmatch in real time: 81835 frames (136 a
  second), each swap copied, none dropped, no GL error, `FAULT`, fence
  timeout or `[E]` line.

#### At GL 1.4.0

The renderer runs at every GL level as at GL 1.1, with
`glDrawRangeElements` by its core name, and takes
`GL_ARB_texture_env_crossbar` at 1.4.0. **Four texture units against
two** (`GlTexUnits` = 2, runs alternated on a quiet host, 2026-11-27):
mean 214.6 against 211.4 fps, so four are 1.5 % faster. Under forced
FSAA and with transparency antialiasing:
[forced FSAA](#forced-fsaa-in-the-opengl-games),
[transparency antialiasing](#transparency-antialiasing).

## OpenGL demos and test programs

The demos and the NeHe lessons ran in the VM with a GTS 250 at each GL
level from the 1.1 subset to 1.4.0, the GL 1.4 test programs at 1.3.0
and 1.4.0 (2026-11-20 to 2026-11-28). The runs level by level, and which
stubs of the first ICD each program called, are in
[history/opengl-runs-2026-11.md](history/opengl-runs-2026-11.md). Each
program was started as in [tests/games.md](../tests/games.md) and
played or watched for about a minute. The ICD logs a stub as `<name>
not implemented` and a GL error as `<entry>: GL error ...`, each once a
process. No run logged a `FAULT`, an `[E]` line or a fence timeout.

### The Serious Sam demos

The First Encounter (1.00c) and The Second Encounter demos reach play at
every GL level to 1.4.0 with no stub called and no GL error, The Second
Encounter also on the test PC (2026-11-30), The First Encounter's intro
on the 8800 GT (the VM, 2026-12-12). **Needs**: GL 1.1 with
`glGetTexLevelParameteriv`. Both get format 1 (32 bpp, depth 24,
stencil 8). The engine asks `wglGetProcAddress` for six names (The
First Encounter) and seven (The Second, among them
`wglGetExtensionsStringARB`) and takes its `EXT` entries from
`OPENGL32.DLL` by `GetProcAddress`, so at 1.4.0 it takes no 1.4 name.
One texture logs "level 0 now 1x1: the other levels must be given
again".

#### The Serious Sam demos: the revolver's flash and the dips

**Neither is a drawing defect** (played by hand and investigated, the
VM, a GTS 250, 2026-11-25).

**The flash** is in one rendered frame whatever the frame rate: a shot
marks the flare, the next frame stretches it to its size at the muzzle
and the frame after to nothing (the Serious Engine 1.10's
`PlayerWeapons.es` `ControlFlareAttachment`). The First Encounter calls
`wglSwapIntervalEXT(0)` and runs at 312 to 318 fps, so that frame lasts
about 3 ms, and the copy without vsync puts at most a band of it on the
screen (0 to 4 bands for 12 shots on the capture device). With the
tab's frame limit at 20 fps, the tab's vsync, or `ogl_iVSyncsToWait 1`
in the game, the whole flash shows, as on the cards of 2001.

**The dips** (The Second Encounter at 1024x768x32 with
`gap_iSwapInterval` 1, its auto demo, a profiling build that logged
every frame over 20 ms). A frame takes the program 4 to 6 ms. Shown for
more than one refresh:

- **The swap's poll stepped over the 0.47 ms blank** in 0.25 and 0.44 %
  of the frames, when the thread lost the processor on its way back
  from the VxD. With the late copy (`gl/design.md` 6) 6 of 16565
  remain.
- **The program over a refresh, 4 to 9 a run**: frames that make
  textures (70 small ones with 70 `BO_ALLOC`s take 4 ms), and frames
  that give the 1x1 shadow maps again into new textures, up to 1.6 ms in
  a `BO_ALLOC` while the GPU is busy and 1.8 ms in the ICD's "level 0
  now 1x1" log line (`gl/design.md` 8).
- **The level's start**: about 25 frames of 50 to 140 ms while the
  engine uploads its textures.

### The Quake III-engine demos

The Jedi Knight II, Elite Force (single player and Holomatch), Soldier
of Fortune II, Medal of Honor and Alice demos reach play at every GL
level to 1.4.0 with no stub called (the VM, 2026-11-21 to 2026-11-27),
Soldier of Fortune II also on the test PC (2026-11-30). **Needs**: as
Quake III.

**The array-lock errors** are the games' own: Jedi Knight II, Elite
Force (single player), Soldier of Fortune II and Medal of Honor each log
`glLockArraysEXT: GL error 501 (GL_INVALID_VALUE): first 0, count 0`
and `glUnlockArraysEXT: GL error 502 (GL_INVALID_OPERATION): no lock
held` once. `GL_EXT_compiled_vertex_array` refuses a lock of no elements
(Mesa too), and the pictures are not affected. The Alice demo takes no
`quit` from its console and ends on `rcremote kill`.

#### Star Wars Jedi Knight II: Jedi Outcast demo

- **Runs**: the menu, `map demo` (the opening crawl, the landing bay,
  play to the first checkpoint), format 3 with the `r_colorbits 16` of
  its `jk2config.cfg`. It uses `GL_EXT_texture_env_add`, anisotropy,
  `GL_EXT_texture_edge_clamp`, `WGL_EXT_swap_control`, multitexture and
  CVA, and compresses by default ([S3TC](#s3tc-in-the-opengl-programs)).
- **At 1.4.0** it takes `GL_EXT_point_parameters` and its entries
  (optional, but the entries are needed once the name is reported). The
  snow in the landing bay falls as points whose size falls with
  distance, from one pixel to three or four, where without it every
  flake is a square of one size (capture frames, A/B, 2026-11-28).
- **A gamma ramp**: the game sets a ramp that reaches full at 128 and
  draws its frame at half (its overbright bit), so a GDI screenshot is
  darker than the screen (menu mean colour 22, 27, 71 against 38, 47,
  137 on the capture). With `+set r_ignorehwgamma 1` it sets no ramp and
  the two agree. The ramp reaches the LUT as the game gives it
  (`core/disp/design.md` 10).

#### Star Trek Voyager: Elite Force demo

The single player (`stvoy.exe`: `+map borg1`, the briefing, the
cutscene, the level) and Holomatch (`stvoyHM.exe`: `+map hm_borg2`) run
with format 1, multitexture, CVA, `GL_EXT_texture_env_add` and
`WGL_EXT_swap_control`, and the array-lock errors. It takes no 1.4 name.

#### Soldier of Fortune II demo

- **Runs**: the menu, `+map demo_col3` (the jungle) and `+map
  demo_liner1` (the ship's deck in the rain), format 1. With its format
  cvars set it compresses ([S3TC](#s3tc-in-the-opengl-programs)). With
  `r_ext_multisample` it draws antialiased ([Multisample pixel
  formats](#multisample-pixel-formats-in-the-opengl-programs)).
- **At 1.4.0** it takes `GL_EXT_secondary_color` and
  `GL_EXT_point_parameters`. `r_we snow init 1000` adds snow on
  `demo_liner1`, which looks alike without the point-parameter rows at
  these distances. On a test build without the rows `r_we snow init
  5000` ended the game twice with a page fault in `SOF2.EXE`'s weather
  code, the ICD's log clean. With the driver it ran.

#### Medal of Honor: Allied Assault demo

- **Runs**: the menu, `+map m3l3` (the briefing, the first trench) at
  800x600, format 1. **Needs** `glDrawPixels` and `glPixelZoom` for its
  background: it times `glDrawPixels` with BGR and with RGB data at
  start and takes the faster.
- **Its glOrtho error** is `glOrtho(0, 0, 0, 0, -1000, 1000)` once at
  renderer start, from the background timing before it knows the
  window's size: left equal to right, which GL answers with
  GL_INVALID_VALUE (Mesa too). Everything draws right.
- **At 1.4.0** its info text has 44 "GL_EXTENSIONS:" lines (about 2.2 KB
  through its 4096-byte `vsprintf`). With S3TC it takes both compression
  names, but the demo's paks hold no `.dds` file.

#### American McGee's Alice demo

The logos, the menu, a new game on Easy: the intro in the engine and
the first level (`+map d_gvillage`). Format 1 with the `r_colorbits 32`
of its `config.cfg`, format 3 (16 bpp, depth 16) at 16 bits. No GL
error, no 1.4 name.

### Gunman Chronicles and MDK

Both run on the test PC with the GeForce GTS 250 (2026-12-17).

- **Gunman Chronicles** (Half-Life's engine) plays right with its
  OpenGL renderer and with its Direct3D renderer.
- **Half-Life's Direct3D renderer** (Gunman Chronicles, Half-Life:
  Uplink): IDirect3DDevice3 (interface 2), pre-transformed vertices
  with two texture coordinates (FVF 0x244), a 16-bit target and a
  16-bit Z buffer. It presents with Blt, not Flip, and sets no ZBIAS.
  Each wall takes two passes: the texture with Z writes and LESSEQUAL,
  then the lightmap without Z writes, blended DESTCOLOR x SRCCOLOR,
  under LESSEQUAL (EQUAL on alpha-tested surfaces such as fences).
  Decals draw without Z writes, alpha blended, under LESSEQUAL. The
  runtime sends the unclipped triangles as indexed lists and the
  clipped ones as fans, with its whole 32768-vertex buffer on every
  call. The two passes' vertices differ in the last bit of y or z, so
  their depths differ by about one ulp. On a float depth the lightmap
  fails in short dashes over a near wall seen at a flat angle (Uplink's
  first room, the VM and the test PC). The HAL gives such a context a
  scaled 24-bit Z buffer (`hal32/design.md` section 14, "The 24-bit
  buffer"): at that wall, over 13 views a few mouse counts apart, 48326
  lightmap pixels fail with float depth and none on the 24-bit buffer
  (`docs/testing.md` 8.4). With whole 16-bit steps a gate that slides
  into a wall shows its bars through it at a distance, as on a real
  16-bit buffer. Four integers a step keep them apart. On the test PC
  with the GeForce GTS 250 Uplink and Gunman Chronicles look right in
  Direct3D, Uplink's `timerefresh` about 500 fps (2026-12-21).
- **MDK** (`MDK95.EXE`, the Windows 95 version that draws by itself
  through DirectDraw) plays right.

### GLQuake, Half-Life: Uplink and Unreal

Both run at every GL level to 1.4.0 with no stub called and no GL error
(the VM, 2026-11-21 to 2026-11-27). **Needs**: GL 1.1.

- **GLQuake 0.97** with the Quake shareware 1.06 data sets 640x480x16
  and gets format 1 (R5G6B5, depth 24, stencil 8). It asks for
  `glColorTableEXT` (NULL with `PalTextures` = 0, `gl/design.md` 8),
  but makes no colour index texture with the ICD: its demo loop ends
  with no conversion count with `PalTextures` 1 (the VM, the 8800 GT,
  2026-12-21). `timedemo demo1`: 946
  to 951 fps after `scr_conspeed 99999`. It sets no swap interval, so at
  the driver's vsync "application" it runs at 59.5 fps. Its setup copies
  3dfx's MiniGL `opengl32.dll` beside `glquake.exe`, which would replace
  Windows' `opengl32.dll` and with it nv50gl.dll.
- **GLQuake after Alt+Tab** (the game's own, left as it is): leaving
  the game switches back to the desktop's mode, and Windows enlarges
  its window to 1024x768 on the way. Back in the game, it sets 640x480
  with CDS_FULLSCREEN and ShowWindow and keeps the large window, so GL
  draws the 640x480 picture at the window's bottom left, below the
  screen. The old ICD does the same (the reference VM on the 8800 GT,
  2026-12-13). Its start is the ICD's matter: `gl/design.md` section 6,
  "A minimised full-screen window".
- **Half-Life: Uplink** (`hldemo.exe -gl`): a new game, the first
  corridor, format 1 at 640x480x16, no entry asked.
- **Unreal (1998)** has no freely distributed demo with OpenGL: the demo
  bundled with Sound Blaster Live! cards carries `GlideDrv`, `SGLDrv`
  and `SoftDrv` only.

### The NeHe lessons

The Visual C++ builds of lessons 1 to 48, from the Wayback Machine's
copies of `nehe.gamedev.net/data/lessons/vc/`. **Needs**: display
lists, the attribute stack, the raster position, 1D textures, selection,
`glCopyTexImage2D`, `glPixelTransferf`, `wglUseFontBitmaps` and
`wglUseFontOutlines`. 46 of the 48 lessons draw what the lesson
describes with no stub called, judged by eye from GDI screenshots (the
VM, 2026-11-21 to 2026-11-27). The pixel format is 3, and 1 for 26, 27
and 29.

| Lessons | What the ICD logs besides the start and end |
| --- | --- |
| 1-18, 20, 22-29, 31-40, 42-45, 48 | nothing |
| 19, 21 | `glHint` for point and line smoothing "kept, not followed". 21 does not end on Esc |
| 30 | `glRotatef: GL error 502 (GL_INVALID_OPERATION): between glBegin and glEnd`: the lesson's own error |
| 41 (volumetric fog) | it requires `GL_EXT_fog_coord` and quits without it. At 1.4.0 it draws its tunnel with orange fog at the far end |
| 46 (FSAA) | it asks for `WGL_ARB_multisample` and calls `glEnable(GL_MULTISAMPLE_ARB)` regardless. It draws antialiased: [Multisample pixel formats](#multisample-pixel-formats-in-the-opengl-programs) |
| 47 (Cg) | does not start: `cgGL.dll` is not on the machine |

Lesson 32's picking scores a hit ("Score: 1") with clicks aimed from the
capture device's latest frame. The selection path itself is judged by
the scene `select/pick`.

### The GL 1.4 test programs

The games of the set and utglr 3.4 reach play at GL 1.3.0 on their
older paths and at 1.4.0 on their 1.4 paths, with no stub called and no
GL error (the VM, a GTS 250, 2026-11-25 and 2026-11-27). The pictures
are capture frames A/B against a test build without the extension's
rows in `caps.c` (2026-11-28). Installing and driving each:
[tests/games.md](../tests/games.md).

| Program | What ran | The 1.4 names it looks for | At 1.4.0 |
| --- | --- | --- | --- |
| Tribes 2 (build 25034) | Training, Charybdis and Shi-Draconis Alpha, 800x600x32 | `GL_EXT_fog_coord` and its entries, the path on by its prefs | takes the fog coordinate |
| ThinkTanks demo, Marble Blast demo 1.3 | a level each, 800x600x32 | `EXT_fog_coord` among the "Disabled Extensions" of `console.log` at 1.3.0 | "Enabled Extensions": `EXT_fog_coord`, "Max Texture Units: 4" |
| IL-2 Sturmovik demo 1.0 | the menus, View Objects, OpenGL at 1024x768x32 | `GL_EXT_secondary_color`, `conf.ini` `TexFlags.SecondaryColorExt=1` | two of its six pixel programs with the colour sum |
| FlightGear 0.9.8a | San Francisco's runway at dusk and at midnight, a GLUT window | `GL_EXT_point_parameters`, `GL_ARB_point_parameters` | takes the EXT entries |
| UT2004 demo 3334, OpenGLDrv | `DM-Rankin` with four bots, 800x600x32 | `GL_ARB_texture_env_crossbar`, otherwise as the UT2003 demo | "Device supports: GL_ARB_texture_env_crossbar" |
| Unreal Tournament 436, utglr 3.4 | `DM-Turbine` botmatch, 1024x768x32 | `GL_EXT_multi_draw_arrays`, `GL_EXT_secondary_color`, `UseMultiDrawArrays` | both, `GL_SGIS_generate_mipmap`, "4 Texture Mapping Units found" |

- **The pictures match** with and without each 1.4 path: Tribes 2's
  tower fades into the red fog alike (mean colour 56.4/3.6/2.1 against
  56.5/3.6/2.1), IL-2's aircraft has no highlight the colour sum would
  show, and FlightGear's runway lights stay round dots of about three
  pixels at these distances.
- **utglr 3.7** says subsystem 5.0 in its PE header (3.3 and 3.4 say
  4.0), so Windows 98 does not load it, and the game falls back to
  `SoftDrv`. 3.4 loads and draws. 3.3 imports `MSVCP60.dll`.
- **`EXT_packed_pixels`**: the Torque games list it among their disabled
  extensions. The name stays out of the string by decision
  ([history.md](history.md), 2026-11-23), and they take no other path
  for it. IL-2 does not end on WM_CLOSE.

### The GL 1.4 tech demos

Six of the nine show their 1.4 feature at GL 1.4.0, Humus'
StencilShadows runs on combine4, and two do not start for runtime DLLs
the machine lacks (the VM, a GTS 250, 2026-11-25 and
2026-11-27).

| Demo | The 1.4 feature | At GL 1.3.0 | At GL 1.4.0 |
| --- | --- | --- | --- |
| Delphi3D TestExt | `GL_EXT_point_parameters` (required) | stops | red points whose size falls with their distance |
| CodeSampler Texture Addressing | `GL_MIRRORED_REPEAT_ARB` (not checked) | GL_INVALID_ENUM, the quad keeps its mode | the "5" mirrored every other copy |
| Paul's Projects, shadow-map tutorial | `GL_ARB_depth_texture`, `GL_ARB_shadow` (required) | stops | the shadows, 661 fps (512 x 512) |
| Paul's Projects, shadow-map demo | `GL_SGIX_depth_texture`, `GL_SGIX_shadow`, `GL_EXT_blend_minmax` | its 8-bit path | "Hardware Shadow Mapping Supported", both paths below |
| Delphi3D shadowmap | `GL_ARB_depth_texture`, `GL_ARB_shadow` (required) | stops | the teapot and torus shadowed, 158 fps |
| Delphi3D stencil shadows | `GL_EXT_stencil_wrap`, crossbar or combine4 | 60 fps on combine4 | stencil wrapping, 260 fps |
| Humus StencilShadows (full screen) | crossbar or `GL_NV_texture_env_combine4` | 60 fps on combine4 | 285 fps |
| NVIDIA SDK 9.5 infinite_shadow_volumes | `GL_SGIS_generate_mipmap` | needs `MSVCP71.DLL` and `MSVCR71.DLL` | on the test PC with Max Payne 2's copies of the DLLs, its shadowed figure (2026-12-05) |
| Humus Volumetric Fogging (2004 build) | `GL_EXT_blend_subtract` | needs `OpenAL32.dll` and `vorbisfile.dll` | not run |

Delphi3D stencil shadows' `glLightf(GL_LIGHT0, GL_SHININESS, 0)` gives
GL_INVALID_ENUM at every level: a material parameter given to a light
(`Renderer.pas`).

#### Paul's Projects' shadow-map demo

Key 3 (24-bit hardware shadow mapping) draws at 570 fps, the default
8-bit path at 384 to 387 fps (the VM, a GTS 250, 2026-11-30). The 8-bit
path draws the depth from the light into a 256 x 256 corner each frame,
reads it back with `glReadPixels(GL_DEPTH_COMPONENT, GL_UNSIGNED_BYTE)`
and gives it to a `GL_ALPHA8` texture (`Main.cpp`, `RenderFrame`). When
the ICD read the depths from the VRAM staging buffer through BAR1, two
bus reads a pixel ([hw/basics.md](hw/basics.md) "MMIO quirks"), the demo
drew 9 frames a second. Through the read-back buffer in system memory
(`gl/design.md` section 3, the timings in section 11) it draws 384 to
387.

## DOS games

The DOS box is the VBIOS's: the driver releases the display, and what
it does during a full-screen DOS program is its help with flips, the
retrace bit and write-combining ([hw/display.md](hw/display.md)
"Release and DOS boxes" has the measurements behind each line here).

### Duke Nukem 3D in a full-screen DOS box

Duke Nukem 3D Atomic (the Build engine under DOS/4GW), `ScreenMode = 1`
(VESA 2.0), 800x600. It runs on both screens with no wrong pictures, and
82 % of its frames come one frame after the one before (the test PC, a
GTS 250, 2026-11-19). **Needs**: a full-screen DOS box, VBE 2.0 with a
linear framebuffer.

- **Its PIF sets a fixed DPMI memory size.** At "Auto" on a PC with a
  lot of RAM, DOS/4GW stops with "DOS/16M error: [6] not enough memory
  to load program". A fixed size (16384 or 32768 KB) lets it start, for
  every DOS/4GW and DOS/16M program in a Windows 98 DOS box.
- **What it does**: VBE mode 800x600x8 with a linear framebuffer, a ring
  of at least seven pages, its clock from the PIT at 120 Hz, one flip a
  frame of the DOS box's 59.8 Hz raster. It flips through VBE 2.0's
  protected-mode interface, eight CRTC writes a flip, 43 to 52 flips a
  second, without waiting for the retrace bit (so its starts spread over
  the raster), and still reads port 3DAh 82000 times a second. Its
  engine draws walls and sprites in columns.
- **What the driver does for it**, each switch in `SETTINGS.md` "The
  switch files", each measurement in [hw/display.md](hw/display.md)
  "Release and DOS boxes": it puts the second screen on head 0 before
  the VBIOS's mode set (`DosSecond`), since the VBIOS alone shows the
  800x600 picture scaled into a 640x480 raster on both screens only
  when port 2 is the primary. It writes the display start's three
  bytes as one (`DosFlip`), which ended the frames shown from a half
  written start. It makes the linear framebuffer write-combining
  (`LfbWC`), which lifts the frames shown one frame after the one
  before from 65 % to 82 %, and the columns stay the limit. It makes
  the retrace bit longer in the card (`DosRetrace`), because a trap of
  port 3DAh cost the game its sound's timing.
- **"Wobbly" pacing** is not the driver holding the game up: every
  120 Hz tick arrives on time, a wait for the retrace misses the pulse
  about once in 500 frames under Windows, and the raster's 59.8 Hz walks
  against the game's 120 Hz clock. Plain DOS is not compared
  ([open-points.md](open-points.md)).

### Doom and Doom II in a full-screen DOS box

Both run in a full-screen DOS box on the test PC, played at length by
hand, with no defects seen (2026-11). Nothing is measured, and the
versions are not recorded. **Needs**: a full-screen DOS box, VGA. On the
8800 GT both run as on the GTS 250 ([The GeForce 8800 GT in the test
PC](#the-geforce-8800-gt-in-the-test-pc-the-dos-box-and-dos-games)).

### Comanche 3

The full game plays on the test PC (2026-12-14). It sets VBE mode 101h.

### Hexen and Wolfenstein 3D

Both run full screen from their PIFs and quit through their own keys
(the test PC, a GTS 250, 2026-12-06). Nothing else is recorded.

## SDK samples and test suites

The sample-by-sample tables are
[tests/sdk/README.md](../tests/sdk/README.md). What the samples taught
is here.

### DirectX 7.0a SDK: DirectDraw samples

All run (the VM, 2026-11-02): the SDK's prebuilt samples
(`DXF/samples/multimedia/ddraw/bin`).

- **DDEx1-DDEx5**: 8-bit flips, GDI text into the back buffer, BltFast,
  colour-keyed sprites, palette animation. DDEx1 showed noise after its
  first flip while the CRTC start writes clobbered a neighbouring
  register (ours, fixed).
- **Donuts** at 640x480x32 flips 59.8 times a second by the host's
  clock, while its own counter shows 62 (the guest's clock runs slow).
  It exposed the flip's take point: with completion timed to exactly the
  take, 2 % of its flips counted done early.
- **Stretch**, **Wormhole**, **FSWindow**: right. **DDOverlay** says the
  adapter has no overlays (none advertised).
- The samples exposed stale VxD handles: a process with a reused process
  id got the previous one's closed handle (runtime.md §2).

### DirectX 7.0a SDK: Direct3D samples and tutorials

All 27 samples and the 5 tutorials run (the VM, 2026-11-03), on the T&L
HAL device unless noted.

- **Boids**: windowed and unthrottled, 188,735 DrawPrimitives2 calls in
  about 20 s. Two Boids side by side draw since the msvcrt fix
  (runtime.md §10).
- **BumpEarth**: a managed V8U8 bump map needs DDCAPS_CANBLTSYSMEM
  (DirectDraw's emulation cannot blit bump formats). **Program bug, not
  ours**: a device rebuild (Alt-Enter) takes `GetMenuState(IDM_U8V8) ==
  MF_ENABLED` to mean V8U8 is there, but by then the item is checked.
  With L6V5U5 offered the rebuild takes that instead, and Alt-Enter
  works both ways (capture, 2026-12-03).
- **EnvCube**: one flip buffer stayed white while the back buffer's
  handle was not registered (flips move handles with memory). It asks
  `D3DRENDERSTATE_ANTIALIAS` SORTINDEPENDENT, which is ignored.
- **ClipMirror** needs user clip planes. **BumpWaves** announced its
  bump map's handle again every frame while the runtime could not load
  it. **MFCTex**: each of its 15 texture-stage presets validates and
  draws what its stages say.
- **Tutorial Enumerate**, **program bug, not ours**: the T&L HAL choice
  exits at once, because the tutorial puts the Z buffer in video memory
  only for `IID_IDirect3DHALDevice` (winmain.cpp:424).
- Billboard, Compress (DXT1), Bend, Dolphin, Filter, Fireworks, Flare,
  Lightmap, Lights, MFCFog, Mipmap, ShadowVol, ShadowVol2, SphereMap,
  StencilDepth, StencilMirror, VBuffer, VideoTex, WBuffer, XFile: right.
  The DX7 reference rasterizer is not installed (runtime.md §7).

### DirectX 8.1 SDK: Direct3D samples

All 34 run, every one on the HAL but VolumeTexture and RTPatch, which
offer the reference rasterizer for features not advertised (the VM,
2026-11-07 to 2026-12-03), the SDK's prebuilt samples on their
default windowed 400x300x32 device.

- **CD3DFont** (in every sample) records a state block and applies two
  per text draw. With state blocks ignored, four samples went black or
  lost their mesh. OptimizedMesh sends 116446 STATESETs in one context.
- **BumpWaves** needs `D3DPTEXTURECAPS_PROJECTED`, or the runtime
  rewrites COUNT3 | PROJECTED to COUNT2.
- **CubeMap**'s teapot uses FVF 0x112 (32 bytes) over a 24-byte vertex
  buffer, legal in DX8, so short strides are accepted.
- **Cull** draws into two halves of its target, each with its own
  viewport and Clear: a Clear is bounded by its own viewport
  (`hal32/design.md` 16, "Clears").
- **PointSprites** on "HAL (hw vp)": 422 fps, the sparks with their
  reflection (MaxPointSize 64). **VertexShader** and **DolphinVS** run
  with hardware vertex shaders, **BumpSelfShadow** and
  **MFCPixelShader** with pixel shaders (its six shaders each compile
  and draw what they say).
- **VolumeFog** needs A8R8G8B8 as a render-target format. Its white fog
  volume is not judged against a reference: the guest's reduced
  reference device renders nothing ([open-points.md](open-points.md)).
- **EnhancedMesh** without tessellation (N-patches not advertised).
  **VolumeTexture** and **RTPatch**: volume textures and patches not
  advertised.

### DirectX 9 SDK samples

Not run. With Direct3D ending at DX8.1 they matter only as DX9
applications on the DX8-level device (runtime.md §8).

### Wine's test suites

Not run on Windows 98 as suites ([environment.md](environment.md) 5.21
says how). Their value is Windows' recorded behaviour. Cases ported into
d3dtest/d3d8test or used as the semantics' source (runtime.md §6-7):
ddraw7 `test_table_fog_zw` and `test_fog_special`, d3d8 `device.c`
`test_multiply_transform`, d3d8 `visual.c` `fog_with_shader_test` and
`cnd_test`, d3d9 `visual.c` `constant_clamp_ps_test`, `texbem_test`,
`texkill_test`, `texdepth_test`, `test_signed_formats` (L6V5U5), d3d8
`test_specular_shaders`, `test_specular_lighting` and `test_fog`
(`shader/frontend/design.md`).

## Topics across titles

### OpenGL in the games directory

What the games in this document ask of an OpenGL driver, read from
their files with `python3 -I tools/linux/glstrings.py --aggregate
--archives`
(read-only, installers included, 2026-11-15, [testing.md](testing.md)
4.2). A name in a file is a name the program binds or looks for, not
one it calls: Wolfenstein's engine and Unreal's OpenGLDrv bind all 336
GL 1.1 entries by name and call a subset, so the lists are upper
bounds.

Quake 2, Quake III Arena (1.11 to 1.32), Return to Castle Wolfenstein, Unreal Tournament, the UT2003
demo and Deus Ex have OpenGL renderers, each named with its build date
in the title's section. **Max Payne 1.05 and Max Payne 2 1.01 have
none**: no OpenGL import, name or module in their 15 and 33 PE files.
Their renderer is `e2driver/e2_d3d8_driver_mfc.dll` (d3d8.dll, and Max
Payne 2's executable also names d3d9.dll). Motorhead, Sega Bass Fishing,
The Neverhood, the AquaNox demo installer and the DOS games use
DirectDraw and Direct3D only, Motorhead also Glide (`glide2x.dll`) and
PowerVR SGL (`sgl.dll`).

The other OpenGL titles' freely distributed demos are installed on the
VM's C: ([OpenGL demos and test programs](#opengl-demos-and-test-programs)).

### What the programs ask of the GL version

**No program reads the version number or asks for a GL 1.3 core
entry** (`glstrings.py` over the OpenGL titles, the demos and the NeHe
lessons, ASCII and UTF-16, 2026-11-22 and 2026-11-23, confirmed by the
runs at each level). The renderers print `GL_VERSION`, and Alice and
Medal of Honor stop on a NULL one. The Serious Engine names the GL 1.2
core names `glDrawRangeElements` and the 3D texture entries beside their
`EXT` names and asks for none of them. The UT2003 demo asks for
`glDrawRangeElements` by that name, which `GL_EXT_draw_range_elements`
hands out at 1.1 and the version from 1.2 on. Only Unreal Tournament's
and Deus Ex's renderers name `glCompressedTexImage2D`, and neither asks
for it. The `ARB` names of 1.3's features are what the games use:
multitexture in every Quake III-engine game, both Serious Sams, Unreal
Tournament, Deus Ex and NeHe lesson 22, `glCompressedTexImage2DARB` in
Medal of Honor, `GL_ARB_multisample` in Soldier of Fortune II and
lesson 46. No program names `glBlendColor` or `glBlendEquation`.

### The `GL_EXTENSIONS` bound of the Unreal engine

**Unreal Tournament 436 and Deus Ex 1.112fm fault at start-up on a
`GL_EXTENSIONS` of 1000 to 1023 bytes: the bound is 999 bytes, and the
driver's string is 984** (43 names, [gl/design.md](../gl/design.md) 7).
With a 1015-byte string both faulted ("invalid page fault in module
KERNEL32.DLL", 2026-11-27). Test builds that padded the string ran both
at 999 bytes and faulted at 1000 (the VM, a GTS 250, 2026-11-28). The
cause is in the games' launchers (`UnrealTournament.exe` and
`DeusEx.exe`, the same code, read with `objdump`):

- `OpenGLDrv.dll` logs the string when it is shorter than 1024 bytes
  (`debugf(NAME_Init, "GL_EXTENSIONS : %s", ...)`).
- The launcher's log device (`FOutputDeviceFile::Serialize`) builds each
  line in `TCHAR Ch[1024]` with `_vsnwprintf(Ch, 1024, ...)`, so a line
  of 1024 characters or more gets no terminator. The copy into `ANSICHAR
  ACh[1024]` right above it on the stack then runs on past `Ch`, reads
  its own bytes back and writes 0x7f up the stack over the return
  address.
- The line is "Init: " (6) + "GL_EXTENSIONS : " (16) + the string + CR
  LF (2): it fits up to a string of 999 bytes.

A string of 1024 bytes or more is not logged and would pass, but Quake
III 1.11 keeps only 1023. 15 bytes are left, and
`GL_IBM_texture_mirrored_repeat` (31 with its space, asked for by no
program here) stays in `caps.c`'s `pending[]`. Unless `PalTextures` is 0
the two paletted names (54 bytes) take the place of `GL_NV_blend_square`,
`GL_ARB_window_pos` and `GL_SGIS_texture_lod`, which no program here
asks for (`gl/design.md` 7).

### S3TC in the OpenGL programs

With `GL_ARB_texture_compression`, `GL_EXT_texture_compression_s3tc` and
`GL_S3_s3tc` reported, every OpenGL program the VM has reaches play as
without them, and the games that ask for compression get it with no
garbage and no holes (a GTS 250, 2026-11-23). Who compresses what (the
renderers read with `objdump -d`, the cvars' defaults):

- **The driver compresses** for every Quake III-engine game that asks:
  they pass RGBA bytes to `glTexImage2D` with an S3TC internal format
  and build their mip chains to 1x1. `GL_RGB4_S3TC` through `GL_S3_s3tc`
  (Quake III, Elite Force, Alice, and Wolfenstein and Jedi Knight II
  when only that name is there), DXT5 for every image in Wolfenstein
  through the EXT name, DXT1 and DXT5 in Jedi Knight II, 0x83F0/0x83F3 in
  Soldier of Fortune II when its format cvars name them.
- **Precompressed data** comes from the Unreal engines and Medal of
  Honor through `glCompressedTexImage2DARB`: RGB DXT1 in Unreal
  Tournament and Deus Ex, RGBA DXT1, DXT3 and DXT5 on 2D textures and
  cube maps in the UT2003 demo, `.dds` files in Medal of Honor. The
  generic `GL_COMPRESSED_RGB(A)_ARB` only in the Serious Engine.
- **On by default** in Quake III 1.11, Jedi Knight II, Medal of Honor
  and the UT2003 demo. Off in Quake III 1.32, Elite Force, Alice,
  Wolfenstein's installed configuration, Unreal Tournament, Deus Ex and
  the Serious Sams. Soldier of Fortune II's format cvars name
  placeholders that compress nothing.

| Program | Run | Result |
| --- | --- | --- |
| Quake III Arena 1.11 | `demo001` timedemo, compression on by default, then off | 321.7 and 322.2 fps against 317.5 and 316.8. 2649 K texels (RGB DXT1) in 383 ms |
| Quake III Arena 1.32 | `demo four` with `r_ext_compressed_textures` 1 and 0 | 327.8 and 329.2 fps against 324.6 and 323.7. 2469 K texels in 320 ms |
| Wolfenstein 1.0 | escape1 with compression on, then off | 7666 K texels into DXT5 in 800 ms. The level loads in 1.47 s against 1.20 s |
| Jedi Knight II, Elite Force, Alice demos | a level each, compression on | 12600, 3146 and 2278 K texels in 1490, 497 and 361 ms |
| Soldier of Fortune II demo | `r_tf_solid_compressed GL_COMPRESSED_RGB_DXT1`, `r_tf_alpha_compressed GL_COMPRESSED_RGBA_DXT5` | 24835 K texels in 3201 ms |
| UT2003 demo, OpenGL | the fly-by, back to back with a build without the rows | its warning about S3TC gone, **213.7 and 213.7 fps against 204.3 and 204.3** |
| Serious Sam TSE demo | `tex_iNormalQuality` 33 | the generic format becomes DXT5: 12186 K texels in 1383 ms |
| Medal of Honor demo, Unreal Tournament, Deus Ex | compression on | the entries asked and given, but their data hold no compressed texture |

Every picture looks right. The encoder's cost lies in the level's load
(`gltest dxtspeed`: a 256x256 image in 9.4 ms as RGB DXT1, 6.4 ms as
DXT5, against 0.13 ms uncompressed).

### Multisample pixel formats in the OpenGL programs

With the nine pixel formats with 2, 4 and 8 samples offered (formats 4
to 12, after the plain 1 to 3) and the WGL extension-string,
pixel-format and multisample names reported, every OpenGL program the
VM has sets the format it set without them, and no program gets samples
it did not ask for. Frame rates equal the build's without the rows
within a percent (a GTS 250, the VM, 2026-11-23 and 2026-12-03).
Formats 4 to 12 describe as their plain twins (a descriptor has no field
for samples), so `ChoosePixelFormat` picks 1 and 3 as before, and the
Quake III-engine games print "...35 PFDs found" and select format 1.

Only two programs ask. **NeHe lesson 46** asks `wglChoosePixelFormatARB`
for colour 24, alpha 8, depth 16 and 4 samples (then 2), with a context
current. **Soldier of Fortune II** opens a "Multisample Check" window at
every start and asks with no context current for `r_ext_multisample`
samples. The Serious Engine multisamples only through the 3dfx T-buffer
(not offered).

| Program | Run | Format set | Result |
| --- | --- | --- | --- |
| Soldier of Fortune II demo | `r_ext_multisample 4`, 2 and 8 | **7**, **4** and **10** | "samples(4)". **The rifle's sight has blended edges where the run without stair-steps** |
| Soldier of Fortune II demo | `r_ext_multisample 4` on a 16-bpp desktop | **9** (colour 16, depth 16) | the jungle right |
| Soldier of Fortune II demo | `r_ext_multisample 2` beside the tab's FSAA at 4x | 4, "msaa 2x of its pixel format" | **the format's samples win** |
| NeHe lesson 46 | windowed and full screen | 3, then **9** | **edges antialiased** (538 of 750 edge columns partly covered), 0 after Space toggles `GL_MULTISAMPLE` off |
| NeHe lesson 46 | on a 16-bpp desktop | 3: no format has 24 colour bits and alpha | drawn right with its plain format |
| `gldemo ms=4` | windowed and full screen | 7 | `GL_SAMPLES` 4, 0 failures |

Soldier of Fortune II standing at the start of `demo_col3`: 333 fps at
no samples, 266 to 285 at 2x, 200 to 222 at 4x, 173 at 8x.

### Forced FSAA in the OpenGL games

The driver tab's FSAA reaches the OpenGL games, which see nothing and
need no setting: the ICD gives the window multisampled buffers and logs
them once (`drawable 1024x768x32: fsaa 4x forced by the driver's
setting (4x asked) ... 39936 KB in all`). Quake III 1.32 and the UT2003
demo run at a forced 2x, 4x and 8x with antialiased edges and textures
as sharp as at 1x (a GTS 250, the VM, 2026-11-16, 1024x768x32, vsync
off):

| Tab's FSAA | Quake III 1.32 `demo four` | UT2003 fly-by, OpenGL | UT2003 fly-by, Direct3D |
| --- | --- | --- | --- |
| application (1x) | 281.4-287.3 | 197.4-198.3 | 247.6, 249.3 |
| 2x | 200.8 | 124.4 | |
| 4x | 152.1, 152.4 | 90.8, 90.9 | 129.0 |
| 8x | 110.8 | 62.5 | |

At 4x the UT2003 demo's frame costs OpenGL 6.0 ms more and Direct3D 3.7
ms. Inferred, not measured apart: the renderer calls `glFinish` every
frame, so the GPU's added time adds to the CPU's instead of overlapping
it. The resolve and the copy are 1.1 ms of it ([hw/3d.md](hw/3d.md)). A
GDI screenshot during a run stalls the game for about 0.68 s.

### Transparency antialiasing

With the GeForce tab's "Transparency antialiasing" on and a forced 4x
or 8x, the alpha-tested cutouts of the Serious Sam TFE demo, Quake III
Arena 1.32 and 3DMark2001 SE's Car Chase and Advanced Pixel Shader tests
get antialiased edges. The cutouts the programs blend are left alone,
and 3DMark2001 SE's score moves within the spread between runs (a GTS
250, the VM, 2026-12-01 to 2026-12-02). What the driver does:
[hal32/design.md](../hal32/design.md) section 15 and
[gl/design.md](../gl/design.md) section 6. The card's masks and the
probe's cost: [hw/3d.md](hw/3d.md) "In OpenGL".

| Program | Alpha-tested draws (the drivers' `taa:` census lines) | Taken |
| --- | --- | --- |
| Serious Sam TFE demo (OpenGL) | `GL_GEQUAL` 0.5, blending off: the palms' fronds, keyed brushes | yes |
| Quake III Arena 1.32 | `GL_GEQUAL` 0.5 with blending off, and with blending that reads the source alpha | the first |
| 3DMark2001 SE, Car Chase | GREATEREQUAL 128, blending off | yes |
| 3DMark2001 SE, Advanced Pixel Shader | GREATEREQUAL 107 and 128 into the back buffer (the vegetation, the reeds), others into single-sampled render targets | the first |
| 3DMark2001 SE Nature, the UT2003 demo, DX7 SDK Billboard | alpha tests with blending that reads the source alpha | no |

Plain alpha to coverage turns the fronds' partly transparent texels into
a see-through stipple of the 2 x 2 dither. With the alpha sharpened by
its derivatives the fronds and reeds stay solid, and only a band about a
pixel wide at their edges takes partial coverage, which made it the
default ([history.md](history.md) "Decision log" 2026-12-02). At 2x the
coverage levels are too coarse, so 2x is not taken.

| Forced FSAA, transparency antialiasing | 4x off | 4x on | 8x off | 8x on |
| --- | --- | --- | --- | --- |
| 3DMark2001 SE, 3DMarks | 12466, 12450 | 12431, 12449 | 8589, 8576 | 8580, 8578 |
| Advanced Pixel Shader (fps) | 175.6, 175.7 | 174.2, 174.1 | 116.9, 116.5 | 116.1, 116.1 |
| Serious Sam's frozen view, 640x480 | 266, 265 | 248, 247 | 230, 230 | 215, 217 |
| Quake III 1.32, `demo four` | 162.7 | 163.3 | 112.9 | 112.9 |

The sharpened alpha costs its pixel program's remap (seven instructions)
in every draw the decision takes, which in Serious Sam is most of the
scene (-6 to -7 %). With the switch off nothing changes.

### OpenGL against Direct3D: where the time goes

Measured with the UT2003 demo's fly-by, where both renderers draw the
same frames (a GTS 250, the VM, 2026-11-16, 1024x768x32, builds and
renderers alternating run by run on one boot). The per-frame lines of
the ICD are described in [testing.md](testing.md) 4.3.

With the read-back after each copy, a frame of the fly-by held 257
array draws, 2.2 MiB of vertices copied into the ring, 76 K command
words and 18 kicks, and the botmatch's 322 draws and 3.4 MiB. Quake
III's `four` copied 196 KiB a frame, 159 of it from locked arrays, and
Quake 2's `demo1` made 1321 `glBegin` draws a frame.

OpenGL ran the fly-by at 79 % of Direct3D at 1024x768 (5.07 against
4.01 ms a frame) and 84 % at 640x480. At 1024x768 the GPU at its boot
clocks limits both. A sampling profile (`eipsample.py`) put nv50gl.dll
at 62.2 % of the CPU's time (glFinish's wait 16.9 %, `memcpy` 17.8 %)
and nv50hal.dll at 52.1 % (pushbuffer and fence waits 12.6 %, its SSE2
copy 9.9 %).

**Direct3D copies half the bytes, not cheaper bytes**: both copies move
2.6 to 2.9 GB/s, the BAR1 write rate under VFIO. The HAL reuses a copy
inside a DrawPrimitives2 call (73 % of its draws), which GL's client
arrays cannot. Every OpenGL array draw also sends its whole vertex
binding and `VERTEX_ARRAY_FLUSH`, where the HAL keeps a binding that did
not change (77.8 against 56.7 thousand command words a frame). Ring 0
follows the kicks, because nv50gl.dll asks the driver's anisotropy
setting at each batch's first textured draw through `GetTickCount`, a
PIT read in the VM ([environment.md](environment.md) 5.18). Asking less
often or kicking less gains no frames.

**Without the read-back after a vertex copy** (A B A B on one boot):

| Program | With the read-back | Without | Means | glFinish's wait a frame |
| --- | --- | --- | --- | --- |
| UT2003 fly-by | 196.7-198.2 | 199.4-201.8 | +1.6 % | 0.92 to 1.51 ms |
| UT2003 botmatch, 12 bots | 112.1-114.8 | 123.9-126.2 | +10.6 % | 0.13 to 0.29 ms |
| Quake III 1.32 demo four | 277.8-285.2 | 284.8-290.1 | +2.2 % | 1.12 to 1.58 ms |
| Unreal Tournament 436 CityIntro | 223.1-225.7 | 230.3-233.7 | +3.7 % | 0.88 to 1.45 ms |
| Quake 2 3.20 demo1 | 283.9-287.0 | 370.7-371.7 | +30.1 % | 0.44 to 1.48 ms |

With the read-back the profiles put it at 9.4 % of the fly-by's CPU
time, 10.8 % of Quake III's, 14.6 % of Unreal Tournament 436's intro and
41.7 % of Quake 2's demo1, where it came once a `glEnd`. Every glFinish
wait grows by about what the read-backs cost, so all are
limited by the GPU at 1024x768 in the VM. The botmatch, the most
CPU-bound array program, gains most among them, and Quake 2, whose
read-back came once a `glEnd`, nearly a third.

### The GeForce 8800 GT in the reference VM

The titles on the 8800 GT (VBIOS 62.92.12.00.04, the driver's thermal
input set, [hw/8800gt.md](hw/8800gt.md) "The GeForce 8800 GT") in the VM,
2026-12-12, 1024x768x32, vsync off. The GTS 250 column is the figure on
record from an earlier build, so a difference in it is no measure of the
card. Every title runs as on the GTS 250, and the logs have no FAULT
line.

| Title | The 8800 GT | A GTS 250 on record |
| --- | --- | --- |
| 3DMark2000, 3DMark2001 SE | 21801, 26250 3DMarks | 20318, 23432 |
| Quake III Arena 1.32, `demo four` | 375.0 and 376.5 fps | 322.8 to 324.9 |
| Quake 2 3.14, `demo1.dm2` | 472.6 and 472.9 fps (641.5 at 800x600) | 382.4 to 383.4 |
| UT2003 demo, the fly-by | Direct3D 296.0 to 296.4 fps, OpenGL 261.8 | Direct3D 249 to 250, OpenGL 212.9 to 213.7 |
| Unreal Tournament 436, the intro fly-by | Direct3D 234.6 and 235.8 fps, OpenGL with one unit 265.1 | Direct3D 218.5 and 229.8, OpenGL 173.5 |
| Max Payne, Max Payne 2, Deus Ex, the Serious Sam TFE demo, the Shadows of the Empire demo | right | runs |

The DOS games are not run on this card in the VM (a full-screen DOS box
there can end in the VBIOS-image crash, [open-points.md](open-points.md)
"Crashes inside the VBIOS image, in the VM only").

### The GeForce 8800 GT in the test PC: the DOS box and DOS games

The DOS box round trip, Doom, Doom II, Duke Nukem 3D, Comanche 3's
menus, `LFBTEST` and `VBEPACE` run as on the GTS 250, with no `[E]` line
in the driver's log and the desktop back at 1024x768x32 after each (the
test PC on its present board, 2026-12-12).

| Run | The 8800 GT | A GTS 250 on record |
| --- | --- | --- |
| MS-DOS Prompt: Alt+Enter 10 times, then `exit` | every state shows its text, 5 releases, 10 mode sets answer 0 at the first try | the round trip of [testing.md](testing.md) |
| Duke Nukem 3D | VBE mode 103h, 4758 of 5021 starts one frame after the one before (mostly the title and menus) | 82 % in play |
| Comanche 3 | VBE mode 101h, 4213 of 4219 starts one frame apart | played by hand |
| `LFBTEST 12` | VBE 3.0, 14336 KB, 19 modes, 0 of 307200 pixels differ | the bars in their frame |
| `VBEPACE 10 vm` | the retrace bit 399 us, rows 434 us a page, columns 40 ns a byte | 399 us, rows 500 us a page, columns 96 ns a byte |

Every return to the desktop logs one `[W] disp: core init` line: the
display channel settles after 20 to 33 ms and the mode set answers 0
([hw/display.md](hw/display.md) "The core channel").

### The bare-metal runs on the test PC

Every timedemo and benchmark completes, each of the three first-group
games ran 30 minutes and the UT2003 demo ten, with no GL error, no
`FAULT`, no fence timeout and no `[E]` or `[W]` line in the driver's log
(the test PC on its previous board with a Core i3 540, a GTS 250,
2026-11-18, 1024x768x32, vsync off). Quake 2 ran as its 3.20
executable ([Quake 2](#quake-2)).

| Game | Run | The test PC | The VM, a GTS 250 (2026-11-16) |
| --- | --- | --- | --- |
| Quake III 1.32 | `demo four` | **298.1-299.7** | 232.6-234.9 |
| Quake 2 (3.20 executable) | `demo1.dm2`, `demo2.dm2` | **381.7-382.2**, **383.5, 383.7** | 214.4-214.9 |
| UT2003 demo | fly-by, Direct3D / OpenGL | **232.7, 233.1** / **197.4, 197.4** | 249.3-250.4 / 196.5-198.9 |
| | botmatch, 12 bots, Direct3D / OpenGL | **120.5, 119.0** / **113.6, 113.5** | 130.7-136.5 / 115.3-115.5 |
| Unreal Tournament 436 | intro fly-by, Direct3D / OpenGL with one unit | **211.1** / **217.1** | 218.5, 229.8 / 173.5 |

The CPU-bound botmatch is lower than the VM's on both renderers: the
CPU on that board is slower than the reference host's
([hardware.md](hardware.md)). Thirty minutes each, with every swap
copied and none dropped: Quake III's `demo four` in a loop (358
timedemos at 299.0 to 299.8 fps), Quake 2's two demos in turn (984
plays, 856 million `glBegin` draws), Wolfenstein's single player with a
saved game loaded every 3 minutes (`cg_drawFPS` 190 to 571 fps by
level), and the UT2003 demo's botmatch in real time for 600 s. Two
Quake 2 instances full screen at once both ran and quit cleanly.

**On the test PC's present board** (a Core i5-3470): the UT2003 and
UT2004 demos, the Serious Sam TSE demo and the Soldier of Fortune II
demo ran without a fault, played by hand (2026-11-30). With the 0.10.0
kit installed through the INF, Quake III 1.32's `demo four` ran at 383.7
fps (2026-12-08). **Every title of the Start menu starts** from its
shortcut ([tests/games.md](../tests/games.md) "On the test PC", GDI
screenshots, 2026-12-05), except Quake 2, whose installed configuration picks its software renderer, and
Humus' volumetric fog demo, which lacks its DLLs.

**With the scaled 24-bit Z buffer as the one design for pre-DX7 16-bit
Z** (`hal32/design.md` 14, the GTS 250, played by hand, 2026-12-21): Half-Life: Uplink and Gunman Chronicles
in Direct3D look right, and Motorhead, FIFA 2000, Road Rash, Shadows of
the Empire and Unreal Tournament look right and run well. The demos of
Tomb Raider III (the India demo) and Drakan: Order of the Flame run
well and look right too. All three kinds of pre-DX7 context appear in
the log of that session (interfaces 0, 1 and 2), with no error line.

### The test tools' own quirks

What the project's tools do that is not the driver, so nobody chases
it. Three are the card's arithmetic and live in [hw/3d.md](hw/3d.md):
d3dtest's line scene differs from D3D's rules in 11 pixels, a quad of
constant z does not store exactly z (so the scenes use depth clears),
and d3d8test fsaa at 8x leaves out a diagonal edge two sample positions
lie on. Settings the tools leave behind and the Run dialog's history
are in [environment.md](environment.md) 5.16 and 5.4.

- **d3dtest against the RGB device**: the RGB device is not exact on
  edges through pixel centres, so the comparison scenes keep vertices
  and texel edges off the pixel grid.
- **ddtest** follows GDI's 16-bpp read rule on a 16-bit desktop
  (runtime.md §11), covers the screen with its window so that Explorer's
  repaint after a mode change does not hit its blits, and times its
  vsync checks by the measured frame. Without SSE2 the HAL refuses to
  load and ddtest reports 73 failures, as expected.
- **Console tools** (nvblit and the like) need `start /m`, or their
  window's repaint on exit erases the drawing (runtime.md §11).

### Program bugs that are not ours

- **BumpEarth** (DX7 SDK): fails on a device rebuild when only V8U8 is
  offered (`MF_ENABLED` test on a checked menu item).
- **Tutorial Enumerate** (DX7 SDK): a system-memory Z buffer for the T&L
  HAL device.
- **3DMark2001 SE Advanced Pixel Shader**: the 1-pixel horizon lines.
- **Deus Ex**: its log is never flushed (cut at 4096 bytes).
- **Unreal Tournament 436 and Deus Ex 1.112fm, OpenGLDrv**: the fault on
  a `GL_EXTENSIONS` of 1000 to 1023 bytes, and Unreal Tournament's dark
  lightmap frames ([The black
  flicker](#the-black-flicker-of-lit-surfaces-in-the-fly-by-the-games-own)).
- **Quake III's `r_primitives 3`** passes the unit's number as the
  target of `glMultiTexCoord2fARB`, which gl/ takes.
- **The Quake III-engine demos' array-lock errors** and **Medal of
  Honor's `glOrtho`** ([The Quake III-engine
  demos](#the-quake-iii-engine-demos)).
- **NeHe lesson 30** calls `glRotatef` between `glBegin` and `glEnd`.
  **Delphi3D stencil shadows** gives a material parameter to a light.
