# W98NV50 release notes

W98NV50 is a Windows 98 driver for GeForce 8 and 9 series cards. Below
you find what each release brings, what it was tested with and what
was known not to work, newest first. To install, follow `INSTALL.md`.
The settings are in `SETTINGS.md`, the tested games in `GAMES.md`, and
troubleshooting and today's known limits in `TROUBLESHOOTING.md`.

## W98NV50 0.14.2

This release repairs what games ran into. Halo runs, games with many
effects stutter less, and the old picture no longer flashes up when a
game changes the resolution. To update from 0.14.1, follow `INSTALL.md`
section 7.

### What is new

- **Halo: Combat Evolved** runs, with its lights and energy shields.
  DirectX 8 and 9 games get volume textures and textures in the size of
  the screen for it.
- **Games see driver version 10.14.2.0.** They compare it with NVIDIA's
  version numbers, and 0.14.2.0 is lower than any of those. The driver's
  own version stays 0.14.2.
- **Fewer stutters** in games with many effects. Unreal Tournament 2003
  dropped a frame now and then, in Direct3D and more often in OpenGL.
- **No leftovers of the old picture** flash up when a game changes the
  resolution, as Thief II does for its books.
- **Softer clouds in 16-bit Direct3D games.** See-through layers, such
  as the clouds of Thief II, fade in much finer steps than before.
- **Games with very many textures start in Direct3D.** The Slave Zero
  demo ended at its start, since the driver took no more than 4096
  pictures at once.
- **No wrong colours from a texture that a game drops** right after
  drawing with it, in Direct3D. The driver could free its memory while
  the card was still using it. Versions 0.12.0 to 0.14.1 have this
  fault. We know it from a test program, not from a game.
- **OpenGL works after a DOS box on the VESA fallback**
  (`NativeDisplay=0`). A new OpenGL program could fail there.
- **`INSTALL.BAT` updates the driver from the DOS prompt.** In earlier
  kits it said "files copied" there and copied nothing. If you updated
  that way, you may still run an older version. The GeForce tab shows
  which one it is.

### What it needs

The same cards and the same Windows as 0.14.1.

### Tested with

- **A real PC** with a GeForce GTS 250: the DirectDraw, Direct3D and
  OpenGL test programs, without a failure, and OpenGL after a
  full-screen DOS box on the VESA fallback.
- **Games** there: Halo, Thief II and its demo, Gunman Chronicles,
  Half-Life: Uplink, Max Payne, Motorhead, Quake 2, Return to Castle
  Wolfenstein, Shadows of the Empire and its demo, Unreal Tournament,
  the demos of Unreal Tournament 2003 and 2004, Deus Ex, 3DMark2000,
  and Duke Nukem 3D at 800x600.
- **A second PC** with a GeForce 8800 GT and two screens, with an
  earlier build of this version: the same test programs and six
  games. That build had neither the softer clouds nor the two texture
  repairs yet.
- **The Slave Zero demo** ran in Direct3D in a virtual machine only.

### Known issues and limits

- **An HDMI screen can stay dark in a full-screen DOS box** when a
  second screen is on.
- **Halo shows no bullet marks.** Its "Decals" setting stays off.
- The other limits of 0.14.1 stay. See `TROUBLESHOOTING.md` "Known
  limits".

## W98NV50 0.14.1 (2026-12-31)

To update from 0.14.0, follow `INSTALL.md` section 7.

### What is new

- **Thief II shows its fog.** The game has it switched off at first:
  turn on Options > Video > Advanced Options > Fogging.

### What it needs

The same cards and the same Windows as 0.14.0.

### Tested with

- **A real PC** with a GeForce 8800 GT: the Direct3D test programs and
  the Thief II demo.

### Known issues and limits

- The limits of 0.14.0 stay.

## W98NV50 0.14.0 (2026-12-29)

Every game can have its own settings, VESA DOS games run faster, and
the HDMI socket of the GeForce 9800 GT works. To update from 0.13.0,
follow `INSTALL.md` section 7.

### What is new

- **Settings for each game**: give a game its own V-sync, frame limit,
  antialiasing or anisotropic filtering. All other games keep the
  general settings. `SETTINGS.md` "Settings for one game" says how, also
  for games that start through a launcher.
- **Settings that are easier to find**: the driver's tab in Display
  Properties > Settings > Advanced... is now three. "Output" has the
  screens. "Games" has V-sync, the frame limit and the picture quality,
  for all games or for one. "GeForce" has the fan, DOS games and the
  card. They fit on the screen at 800x600, and "Copy" puts the lines a
  report needs on the clipboard.
- **Faster VESA DOS games**: they draw into ordinary memory now, the
  shadow framebuffer. Duke Nukem 3D at 800x600 keeps its 60 frames a
  second in front of a mirror, where it fell to about 21. If a game
  shows a wrong picture, untick "Faster VESA graphics" on the GeForce
  tab. `SETTINGS.md` says what it does.
- **HDMI on the GeForce 9800 GT**: a screen on its HDMI socket works,
  alone or as one of two. The Output tab names the sockets. A screen
  the driver cannot identify gets a picture too, on the socket that
  showed the start-up screens.
- **No more tearing in games that copy their pictures to the screen**,
  for example Half-Life in Direct3D. With V-sync "Always on" they wait
  for the refresh now, and they follow the frame limit.
- **No more flickering column at the left edge** of older Direct3D
  games when antialiasing is forced in the driver, for example in
  Motorhead.
- **No more black bands** in games that draw on a picture still on the
  screen, for example the Driver demo with V-sync off. With
  antialiasing on, set V-sync to "Always on" for these games.

### What it needs

As before: a GeForce GTS 250 (`10DE:0615`), a GeForce 8800 GT
(`10DE:0611`) or a GeForce 9800 GT (`10DE:0614`) as the PC's only
display adapter, Windows 98 Second Edition with DirectX 9.0c
recommended and a CPU with SSE2.

### Tested with

- **A real PC**: the PC of 0.13.0, with a GeForce GTS 250.
- **A virtual machine**: the one of 0.13.0, with a GTS 250 passed
  through. HDMI was tested there with a GeForce 9800 GT and an earlier
  build of this version.
- **Installing**: from Windows' standard VGA driver, over a removed
  W98NV50 and over an earlier build.
- The games in `GAMES.md`.

### Known issues and limits

- **An HDMI screen can stay dark in a full-screen DOS box** when a
  second screen is on, see `TROUBLESHOOTING.md`.
- The limits of 0.13.0 stay, except for the HDMI socket. See
  `TROUBLESHOOTING.md` "Known limits".

## W98NV50 0.13.0 (2026-12-25)

A third card, the GeForce 9800 GT. Older Direct3D games run faster,
and 8-bit paletted textures work. To update from 0.12.0, follow
`INSTALL.md` section 7.

### What is new

- **The GeForce 9800 GT** (`10DE:0614`) is supported.
- **A faster depth buffer for older games**: Direct3D games from the
  DirectX 3, 5 and 6 years run faster and draw as clean as before. The
  Half-Life demo in Direct3D gains about 20%.
- **8-bit paletted textures** in Direct3D and OpenGL, for example in
  Final Fantasy VIII, Driver and Quake II.
- **Depths a game writes itself**: older games that write to the depth
  buffer directly now get exact results.
- **The Unreal Special Edition demo** runs through a Glide wrapper, see
  `GAMES.md`.
- **More games tested**: `GAMES.md` has the list.

### What it needs

A GeForce GTS 250 (`10DE:0615`), a GeForce 8800 GT (`10DE:0611`) or
now a GeForce 9800 GT (`10DE:0614`) as the PC's only display adapter,
Windows 98 Second Edition with DirectX 9.0c recommended and a CPU with
SSE2.

### Tested with

- **A real PC**: the PC of 0.12.0, with a GeForce GTS 250 and with a
  GeForce 9800 GT.
- **A virtual machine**: the one of 0.12.0, with the 8800 GT and with
  a GTS 250 passed through.
- The games and benchmarks in `GAMES.md`.

### Known issues and limits

- **The HDMI socket of the GeForce 9800 GT** stays dark under Windows.
  Use its DVI or VGA socket.
- The limits of 0.12.0 stay, see `TROUBLESHOOTING.md` "Known limits".

## W98NV50 0.12.0 (2026-12-20)

A way in for cards the driver does not know yet, and fixes for games.
To update from 0.11.0, follow `INSTALL.md` section 7.

### What is new

- **Trying a card that is not on the list**: the kit's
  `TRY\NV50TRY.INF` offers the driver for the other GeForce cards
  with the G92 chip (8800 GTS 512, 8800 GS, 9600 GSO, 9800 GT, 9800 GTX
  and GTX+, GTS 240, GT 230, GT 330). None of them is tested.
  `INSTALL.md` section 10 says how to try one and what to send us,
  whether it works or not.
- **NV50INFO**, a small DOS program in the kit's `CARDINFO` folder and
  as a download of its own. It reads what we need to know about a
  card and writes it into one ZIP file for a report. It leaves out the
  card's BIOS image. Its last screen gives a verdict: supported, worth
  a try, or not yet. `CARDINFO\README.TXT` says how to run it.
- **The driver names the card it finds** and says in its log whether
  the card is a confirmed one. On a card with a chip it does not know
  it changes nothing on the card, and Windows starts on its standard
  display driver.
- **The 3D engine's start-up program is built for the card found**,
  from the number of shader clusters the card reports. Before, the
  driver carried one fixed program for each of the two supported cards.
- **Fans with temperature steps**: some 9800 GT cards describe their
  fan curve as steps instead of a line. The driver follows these too.
  This has not run on such a card yet.
- **Half-Life in Direct3D**: games on Half-Life's engine, such as
  Gunman Chronicles and the Half-Life demo, showed flickering dashes
  on walls, hatches and window frames with their Direct3D renderer.
  They draw clean now. Older Direct3D games that ask for a 16-bit
  depth buffer get one that behaves as they expect.
- **Older Direct3D games are faster**: DirectX 6 and 7 games that
  draw in many small steps ran far below their speed. The Half-Life
  demo in Direct3D went from 27 to 425 frames a second.
- **Games with many textures**: Direct3D games that hold more than
  1024 textures at once drew the rest white, for example buildings,
  people and cars in Grand Theft Auto III. The driver no longer stops
  at 1024.
- **Games that read the 3D picture back**: a program that reads its
  back buffer each frame, as Grand Theft Auto III does with its
  "Trails" option, ran at one or two frames a second. The same reads
  now take a few milliseconds.
- **Leftovers on the screen**: a full-screen game could show parts of
  the desktop or of an earlier game before it had drawn its first
  picture, as Grand Theft Auto III did before its menu. A game that
  never clears its depth buffer could draw with holes, as the logo
  videos of Max Payne 2 did. New screen and depth buffers start empty
  now.
- **Depths outside the range**: older Direct3D games that send
  finished screen coordinates lost every pixel whose depth lay just
  outside the valid range. The driver draws them at the nearest or
  farthest depth, as Windows expects.

### What it needs

As for 0.11.0: a GeForce GTS 250 (`10DE:0615`) or a GeForce 8800 GT
(`10DE:0611`) as the PC's only display adapter, Windows 98 Second
Edition with DirectX 9.0c recommended and a CPU with SSE2.

### Tested with

- **A real PC**: the PC of 0.11.0 with a GeForce GTS 250.
- **A virtual machine**: the one of 0.11.0, with the 8800 GT and with
  a GTS 250 passed through.
- The games and benchmarks in `GAMES.md`.

### Known issues and limits

- **NV50INFO after "Restart in MS-DOS mode"** stops after its first
  two lines. Start the PC with F8 and "Command prompt only".
- The limits of 0.11.0 stay, see `TROUBLESHOOTING.md` "Known limits".

## W98NV50 0.11.0 (2026-12-14)

A second card and fixes for older games. To update from 0.10.0, follow
`INSTALL.md` section 7.

### What is new

- **The GeForce 8800 GT** (G92, 7 shader clusters, PCI ID
  `10DE:0611`): the desktop, DirectDraw, Direct3D, OpenGL, antialiasing
  and DOS boxes as on the GTS 250. The driver switches on its
  temperature sensor, and it clears a thermal signal that the card's
  BIOS leaves active, which would otherwise halve the core clock. Its
  fan stays as quiet as the card's BIOS sets it.
- **The card's name** in OpenGL's renderer string, the GeForce tab's
  About box and Windows' display settings is the card present.
- **Motorhead**: the car's shadow no longer shows through the front of
  the car.
- **Shadows of the Empire**: the fog in the distance shows, for
  example in "Escape from Echo Base". DirectX 3 games that fog vertices
  they transform themselves get their fog the same way. The letters of
  the demo's font have their right shapes again.
- **GLQuake** starts with its picture. Before, it showed the desktop
  until Alt+Tab.
- **New documents**: `GAMES.md` lists every tested game, `SETTINGS.md`
  explains every setting, `TROUBLESHOOTING.md` what to try when
  something goes wrong, with the manual uninstall.

### What it needs

A GeForce GTS 250 (`10DE:0615`) or a GeForce 8800 GT (`10DE:0611`),
each as the PC's only display adapter. The rest is as for 0.10.0:
Windows 98 Second Edition with DirectX 9.0c recommended and a CPU with
SSE2.

### Tested with

- **A real PC**: the PC of 0.10.0, with a GeForce GTS 250 and with a
  GeForce 8800 GT 512 MB. 3DMark2001 SE with the same build: 23060 on
  the GTS 250, 27013 on the 8800 GT.
- **A virtual machine**: the one of 0.10.0, with the 8800 GT passed
  through.
- The games and benchmarks in `GAMES.md`.

### Known issues and limits

- **GLQuake after Alt+Tab** can show its picture below the screen. That
  is the game's own behaviour. Restart the game.
- The limits of 0.10.0 stay, see `TROUBLESHOOTING.md` "Known limits".

## W98NV50 0.10.0 (2026-12-12)

The first public release, a beta. It runs the Windows desktop, DirectX
games up to DirectX 8.1, OpenGL games up to OpenGL 1.4 and DOS games on
the GeForce GTS 250, with antialiasing, anisotropic filtering and the
driver's own GeForce tab in Display Properties.

### What it does

- **The Windows desktop**, accelerated by the card, at every resolution
  your screen offers (read from its EDID), in 8, 16 and 32 bits, with
  the refresh rates it supports. The driver sets the display modes
  itself and does not depend on the card's VESA BIOS.
- **Two screens** on the card's two DVI-I ports, analog or digital (a
  DVI-to-VGA adapter works for an analog monitor). The second screen
  can show the same picture (clone mode). A screen you plug in while
  Windows runs is found when you open the GeForce tab, and a screen
  with EDID that you pull leaves the list after two rescans. A digital
  flat panel runs at its native resolution, and smaller modes are
  centred, stretched, or stretched keeping the aspect ratio.
- **DirectDraw**, 8-bit palette games included.
- **Direct3D up to the DirectX 8.1 level**: DirectX 3 games that draw
  with execute buffers, DirectX 5, 6 and 7 games with hardware
  transform and lighting, DirectX 8 and 8.1 games with vertex shaders
  1.1 and pixel shaders 1.1 to 1.4. DirectX 3 to 6 games that take
  their depth from the driver's device description get a 16-bit Z
  buffer. Inside the card every depth buffer is 32-bit, so nothing gets
  less precise. Games that ask DirectDraw for 24 or 32 bits or for
  stencil get them.
- **OpenGL 1.4** (`NV50GL.DLL`): all of OpenGL 1.1, display lists, the
  attribute stacks, bitmap fonts and `glDrawPixels`, 1D textures,
  evaluators, stipples, logic operations, selection and feedback, and
  points and lines wider than one pixel included. On top of that come
  the features of OpenGL 1.2 to 1.4: 3D textures, cube maps, the
  combine and dot3 modes, points that shrink with distance (Quake 2's
  particles), the secondary colour, the fog coordinate, automatic
  mipmaps, depth textures and shadow maps. Four texture units.
- **S3TC texture compression** (DXT1, DXT3 and DXT5) in OpenGL. Games
  that ship compressed textures, like the Unreal Tournament 2003 demo,
  load them as they are, and the driver compresses textures for games
  that ask it to.
- **Antialiasing (FSAA)** 2x, 4x and 8x, forced from the GeForce tab
  for Direct3D and OpenGL games and offered to DirectX 8 games that ask
  for it. An OpenGL game can also pick a pixel format with 2x, 4x or 8x
  antialiasing by itself: Soldier of Fortune II does it with
  `r_ext_multisample 4` in its console. The game's own choice wins over
  FSAA forced on the tab. **Anisotropic filtering** goes up to 16x.
- **Transparency antialiasing.** FSAA smooths the edges of polygons but
  leaves the cutouts inside textures jagged: leaves, fences, palm fronds
  and wire. Tick "Transparency antialiasing" on the GeForce tab, under
  the FSAA box, or type `NVSET taa on`, and their edges get smoothed
  too, in Direct3D and in OpenGL. It works with 4x and 8x FSAA, forced
  on the tab or chosen by the game. It is off until you tick it.
- **Vsync in OpenGL**: a picture that just missed the screen's vertical
  blank goes out at once instead of a whole refresh later. The price is
  that the top sixteenth of the screen can tear for one refresh.
- **The GeForce tab** in Display Properties > Settings > Advanced: the
  primary port, the second screen, flat-panel scaling, "Identify
  ports", vsync, a frame limit, anisotropic filtering, antialiasing,
  transparency antialiasing, the fan, and an About box with the
  version.
- **MS-DOS boxes**, full screen and in a window. In a full-screen box
  the driver hands the screen to the card's BIOS cleanly and takes it
  back, shows the game on both screens, writes a page-flipping game's
  display position in one step, stretches the short retrace signal from
  about 0.1 ms to 0.4 ms, and makes the memory of VESA modes
  write-combined. `MINIVDD0.REG`, `DOSFLIP0.REG`, `DOSRETR0.REG` and
  `LFBWC0.REG` switch these off. If the display engine does not come
  back after a full-screen DOS box, the driver tries a simpler mode set
  first, and its own modes again later.
- **Gamma ramps** for games that set their brightness. A game keeps its
  ramp through its own mode changes, and the desktop gets its normal
  colours back when the game ends.
- **When a start fails.** If Windows went to 16 colours after a failed
  start, the driver puts its last good mode back once at the next
  start, and `NVLOG` tells you why the start failed, at the top of
  `C:\NVLOG.TXT`, even in a boot where the driver did not run
  (`TROUBLESHOOTING.md`).
- **Video memory a killed DirectX program left behind** is freed a few
  seconds after the program ends.
- **A driver log** (`NVLOG.EXE` writes `C:\NVLOG.TXT`) for your reports,
  and `NVSET.EXE` for the settings from the command line. `NVSET mode`
  shows the desktop's mode, and `NVSET mode 800x600x16` sets it and
  keeps it, for games that take the desktop's colour depth.

### What it needs

A GeForce GTS 250 with the G92b chip (PCI ID `10DE:0615`). GTS 250
boards other than the two it was tested on should work with the same
ID but were not tried. The installer does not offer the driver for the
other G92 cards. Windows 98 Second Edition with DirectX 9.0c
recommended (tested with 9.0c and 9.0a), a CPU with SSE2, and the GTS
250 as the PC's only display adapter. Windows 98 first edition, Windows
ME and DirectX versions before 9.0a were not tried.

### Tested with

- **A real PC**: an Intel Core i5-3470 on an ASUS P8Q77 (Intel Q77)
  board, Windows 98 SE using 2 GB of its 4 GB, DirectX 9.0a, an MSI GTS
  250 1 GB, an EIZO EV2436W at 1920x1200 on port 1 and a capture device
  on port 2.
- **A virtual machine**: Windows 98 SE with DirectX 9.0c under QEMU/KVM
  on Linux, with a second MSI GTS 250 1 GB passed through, an EIZO
  EV2436W on DVI and analog, and a USB capture card as the second
  screen.
- **Installing**: a fresh install from the kit on a clean Windows 98 SE
  in the virtual machine, following `INSTALL.TXT` step by step, and an
  install over an earlier build on the real PC, each through the driver
  wizard.

Tested with these programs, at 1024x768 in 32-bit colour with the
driver's vsync off unless noted, in the virtual machine unless a line
names the real PC:

- 3DMark2001 SE (Direct3D 8.1): all tests, with 4x FSAA and
  transparency antialiasing too.
- 3DMark2000 v1.1 (Direct3D 7): all 20 default tests, not its CPU test.
- Quake III Arena 1.11 and 1.32, Quake 2 3.14 and Return to Castle
  Wolfenstein 1.0 (OpenGL): play. Quake 2's particles are points that
  shrink with distance.
- Unreal Tournament GOTY, 436 for OpenGL (Direct3D and OpenGL): plays.
- The Unreal Tournament 2003 demo (Direct3D 8.1 and OpenGL): both
  renderers, with its S3TC textures in OpenGL.
- The Unreal Tournament 2004 demo (OpenGL): plays, also on the real PC.
- The Serious Sam demos, The First Encounter and The Second Encounter
  (OpenGL): play, The Second Encounter also on the real PC.
  Transparency antialiasing on The First Encounter's palm fronds.
- The demos of Jedi Knight II, Star Trek: Elite Force, Soldier of
  Fortune II, Medal of Honor: Allied Assault and American McGee's Alice
  (OpenGL): reach play. Soldier of Fortune II also on the real PC, and
  antialiased with `r_ext_multisample 4`.
- GLQuake 0.97 and Half-Life: Uplink (OpenGL): run.
- Tribes 2, the ThinkTanks, Marble Blast and IL-2 Sturmovik demos and
  FlightGear 0.9.8a (OpenGL): run on their OpenGL 1.4 paths.
- The NeHe OpenGL lessons 1 to 48: 46 draw what they describe.
- Max Payne 1.05 and Max Payne 2 1.01 (Direct3D 8): play, with shaders
  in Max Payne 2.
- Deus Ex 1.112fm (Direct3D 7 and OpenGL): loads and plays saved games,
  and runs with its OpenGL renderer too.
- The Thief: The Dark Project demo (Direct3D 6): its mission, Lord
  Bafford's Manor, and its menu on the real PC.
- The Star Wars: Shadows of the Empire demo (Direct3D, DirectX 3
  execute buffers): the Battle of Hoth level, also on the real PC.
- Motorhead with patch 3.1 (Direct3D 5), Sega Bass Fishing (Direct3D
  6), Dink Smallwood 1.08 and The Neverhood (DirectDraw): play, The
  Neverhood's intro on the real PC.
- The DirectX 7.0a and 8.1 SDK samples: all run but the overlay sample
  Mosquito. VolumeTexture and RTPatch offer only the reference
  rasterizer.
- Duke Nukem 3D Atomic at 800x600 VESA (MS-DOS): plays in a full-screen
  DOS box on both screens with no wrong frames, on the real PC.
- Doom, Doom II and Comanche 3 (MS-DOS): play in a full-screen DOS box
  on the real PC. Hexen and Wolfenstein 3D start there.

Scores depend on the CPU far more than on the card at these settings.
`GAMES.md` has the list of tested games as it stands today.

### Known issues and limits

The full list of limits is in `TROUBLESHOOTING.md` "Known limits", and
the workarounds for single games are in `GAMES.md` "Notes". The main
ones:

- **Direct3D ends at the DirectX 8.1 level**, and the card runs at its
  BIOS's start-up clocks.
- **OpenGL stops at 1.4**: no OpenGL 1.5 or 2.0, no shaders, no
  accumulation buffer and no colour-index mode.
- **Transparency antialiasing needs 4x or 8x FSAA** and works on
  alpha-tested cutouts. Cutouts a game blends stay as they are.
- **Direct3D with software vertex processing and FSAA**: polygons over
  the screen's top row and left column lose some of their samples
  there. Hardware vertex processing is not affected.
- **No suspend or standby, no video overlays, no TV output**, and at
  most 256 MB of video memory for programs.
- **A screen without EDID** gets at most 1024x768 at 60 Hz.
- **OpenGL after a DOS box on the VESA fallback**: with
  `NativeDisplay=0`, an OpenGL program started after a full-screen DOS
  box may fail to start (seen in the virtual machine, the cause is not
  found yet).
- **`NV50CORE.VXD` has no Version tab** in Explorer. Its version is in
  the GeForce tab's About box and in the log.
- **Games**: Motorhead ended from its main menu leaves Windows at the
  game's mode until you restart from the keyboard, Unreal Tournament's
  OpenGL renderer shows dark flicker in single frames of its lightmaps,
  Return to Castle Wolfenstein takes a Glide wrapper when one is
  installed, and 3DMark2000's CPU test reports that it cannot run.
  `GAMES.md` "Notes" says what to do about each.
