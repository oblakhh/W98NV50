# nv50-legacy 0.9.0 release notes

nv50-legacy is a display driver for Windows 98 SE and one graphics card,
the NVIDIA GeForce GTS 250. It is written from scratch from public
documentation; NVIDIA never made a Windows 98 driver for this card.
0.9.0 is the first public release and a **beta**: it runs well on the
two PCs it was tested on, and it now needs testing on other people's
machines. Please report what you find (see "Reporting a problem" at the
end).

Contents: What is in 0.9.0; DOS games; Requirements; Installing,
updating and removing; Known limits; Known issues; Tested on; Reporting
a problem; License.

## What is in 0.9.0

- **The Windows desktop**, accelerated by the card: every resolution
  your screen offers (read from its EDID) at 8, 16 and 32 bits per
  pixel, with the refresh rates it supports. The driver sets the
  display modes itself; it does not depend on the card's VESA BIOS.
- **Two screens**: the card's two DVI-I ports, analog or digital (a
  DVI-to-VGA adapter works for an analog monitor). The second screen can
  show the same picture (clone mode). A screen plugged in while Windows
  runs is found when you open the GeForce page (it does not have to be
  there at start-up). A digital flat panel always runs
  at its own native resolution; smaller modes are centred, stretched to
  full screen, or stretched keeping the aspect ratio (your choice).
- **DirectDraw**, including 8-bit palette games.
- **Direct3D up to the DirectX 8.1 level**: DirectX 5, 6 and 7 games
  (fixed-function, hardware transform and lighting), DirectX 8 and 8.1
  games with vertex shaders 1.1 and pixel shaders 1.1 to 1.4.
- **OpenGL**: an OpenGL driver (`nv50gl.dll`) with the parts of OpenGL
  1.1 and the extensions that Quake 2, Quake III Arena, Return to Castle
  Wolfenstein, Unreal Tournament and the Unreal Tournament 2003 demo use.
- **Antialiasing (FSAA)** 2x, 4x and 8x, forced from the driver's page
  for Direct3D and OpenGL games, and offered to DirectX 8 games that ask
  for it; **anisotropic filtering** up to 16x.
- **The "GeForce" page** in Display Properties > Settings > Advanced:
  which port is the primary screen, the second screen, flat-panel
  scaling, "Identify ports", v-sync (application's choice, always on,
  always off), a frame limit, anisotropic filtering, antialiasing, the
  fan (automatic by temperature, a fixed minimum speed, or the card's
  default),
  and an About box with the version.
- **MS-DOS boxes**: full screen (Alt+Enter) and back, and in a window.
  DOS programs in VGA and VESA graphics modes work in a full-screen box
  (see "DOS games" below).
- **Gamma ramps** for games that set their brightness.
- **A driver log** (`NVLOG.EXE` writes it to `C:\NVLOG.TXT`) for bug
  reports, and `NVSET.EXE` for the settings from the command line.

## DOS games

A full-screen DOS box hands the screen to the card's own BIOS, the way
DOS games expect it. The driver prepares that hand-over and helps the
games while they run:

- **A clean switch and return.** The driver parks its display engine
  before the BIOS takes the screen and takes it back afterwards, with a
  second attempt if the first fails. OpenGL and Direct3D programs are
  told the screen is gone, so nothing draws over the DOS picture.
- **Both screens show the game**, whichever port is the primary (the
  BIOS alone would show it on one screen only).
- **No torn or wrong frames.** The BIOS changes a page-flipping game's
  display position in three steps, and the display could take a
  half-written position, showing a frame from the wrong place; the
  driver commits the position in one step.
- **Fewer missed vertical retraces.** Under Windows a game can be paused
  just when the short retrace signal comes and then shows a frame twice;
  the driver makes the signal last about 0.4 ms instead of 0.1 ms.
- **Fast video memory in VESA modes.** The PC's firmware leaves the
  memory a VESA game draws into uncached; the driver makes it
  write-combined, so a row of pixels is written in a fraction of the
  time (an 800x600 page in 0.5 ms on the real PC under "Tested on").

Measured on that PC with two screens: Duke Nukem 3D at 800x600 on
both screens, thousands of page flips with none wrong, 82 % of the frames
at the full 60 a second (65 % before the fast video memory). Every part
can be switched off with a file in the kit: `MINIVDD0.REG` (the whole
DOS-box part, after a restart; `MINIVDD1.REG` turns it back on),
`DOSFLIP0.REG`, `DOSRETR0.REG`, `LFBWC0.REG`. The kit's `BENCH` folder has
the DOS test programs the measurements were made with (`VBEPACE.EXE`,
`LFBTEST.EXE`). Limits are under "Known limits".

## Requirements

- **The card: a GeForce GTS 250 with the G92b chip, PCI ID
  `10DE:0615`.** GTS 250 boards other than the two under "Tested on"
  should work with the same ID but have not been tried. Other G92 cards (GeForce 8800 GT, 8800 GTS 512,
  9800 GT, 9800 GTX/GTX+) are **not supported**: the installer does not
  offer the driver for them. Support for the 8800 GT is planned, not
  started.
- **Windows 98 Second Edition.** Windows 98 first edition and Windows ME
  have not been tried.
- **DirectX 9.0c is recommended** (the DirectX runtime; tested with
  9.0c and 9.0a). Older DirectX versions (8.1, or Windows 98 SE's own
  6.1) have not been tested.
- **A CPU with SSE2** (Pentium 4, Athlon 64 or later; every CPU on a
  board with a PCI Express slot has it).
- **The GTS 250 is the PC's primary and only display adapter**: set in
  the BIOS, with onboard or processor graphics off. This and the other
  BIOS settings worth a look are in `GUIDE.TXT` section 2 (in the
  repository: `install/BAREMETAL.md`).
- **A Windows 98 that already runs on your PC**: with more than 512 MB
  of memory, the usual patches for it (`GUIDE.TXT` section 10 if the
  driver's log shows failed allocations).

## Installing, updating and removing

- **Installing**: the steps are in the kit's `README.TXT`, every dialog
  and the BIOS settings in `GUIDE.TXT` (in the repository:
  `install/README.md` and `install/BAREMETAL.md`). Make a backup of the
  Windows 98 disk first.
- **Updating** from an earlier build (the development builds named it
  nvlegacy): `GUIDE.TXT` section 9. If you install through the INF over
  an earlier development build instead, Windows may say the file it is
  about to copy is older than the one installed (the early builds
  carried a higher internal version number for `NV50.DRV`); answer so
  that the new file is copied.
- **Removing**, and what to do **if the screen stays black**:
  `GUIDE.TXT` section 8.

## Known limits

Things this version does not do, by design or not yet:

- **Direct3D ends at the DirectX 8.1 level** (vertex shaders 1.1, pixel
  shaders 1.1 to 1.4). Games that need DirectX 9 shaders (3DMark03's
  main tests, Far Cry, Half-Life 2) are not supported; whether DirectX 9
  programs that can do without them run on the DirectX 8 level has not
  been tested.
- **The card runs at its BIOS's start-up clocks** (core 400 MHz, shader
  810 MHz, memory 400 MHz), not at the higher 3D clocks NVIDIA's own
  drivers switch to. Every game in the list below is fast at these
  clocks, but fill-rate-heavy scenes are slower than the card's full
  speed. Raising the clocks is not planned.
- **OpenGL is a subset**, built for the games above. Other OpenGL
  programs may draw parts wrong or not at all. In particular, **display
  lists are not implemented** (programs that build them, such as some
  screen savers and demos, draw nothing of them), nor are saving and
  restoring state (`glPushAttrib`/`glPopAttrib`), pixel drawing
  (`glDrawPixels`, `glBitmap`, the raster position: bitmap fonts),
  `glCopyTexImage`, 1D textures, color-index mode, evaluators, stipple,
  logic ops, feedback and selection: 106 of the 336 OpenGL 1.1
  functions. Each missing function is named once in the driver log. OpenGL offers **two texture units**
  (enough for the games above; Unreal Tournament's single-pass fog and
  detail textures stay off). FSAA in OpenGL is forced from the GeForce
  page only.
- **Untested OpenGL games**: the other Quake III-engine games (Jedi
  Knight II, Star Trek: Elite Force, Medal of Honor: Allied Assault,
  Soldier of Fortune II, American McGee's Alice), Serious Sam, and Unreal
  with OpenGL have not been run.
- **No suspend or standby.** Do not use Windows' Standby or the BIOS's
  suspend to RAM: the driver has no resume path and the screen would
  most likely stay dark. Monitor power saving (the screen switching off
  after some minutes) is fine.
- **No video overlays** (DirectDraw overlay surfaces). Video players fall
  back to their other output methods.
- **Programs see at most 256 MB of video memory** (what many Windows 98
  games expect); the driver itself uses all of the card's memory.
- **No TV output**, and no sound over HDMI (the tested boards have none).
- **A screen without EDID** (an old analog monitor, some switch boxes)
  gets at most 1024x768 at 60 Hz. A digital screen's refresh list shows
  only "Optimal" and "Adapter default", since it always runs at its own
  timing.
- **The VESA fallback** (`NativeDisplay=0` under `[display]` in
  `SYSTEM.INI`, for when the driver's own mode setting fails on your
  screen) leaves the display to the card's BIOS: no flat-panel scaling
  choice, no gamma, and returning from a full-screen DOS box can fail
  with a dark screen.
- **Full-screen DOS boxes are the card's BIOS's**: on the tested digital
  screens the BIOS shows every DOS mode in a 640x480 picture at 60 Hz (an
  800x600 game is scaled down into it). Pixels a game writes down a
  column (Duke Nukem 3D's walls and sprites) still cost one trip to the
  card each (about 0.1 us on the real PC), so very busy scenes can drop
  to 30 frames a second for a moment. If a second screen stays without
  the DOS picture on your PC, make the other port the primary on the
  GeForce page; if a DOS box misbehaves, the switch files under "DOS
  games" turn the driver's help off part by part.
- **The primary screen is the one Windows started on**: a screen plugged
  in later becomes the second screen; it can be made the primary on the
  GeForce page or is chosen by the usual rule at the next start. An
  analog screen without EDID pulled while it shows the desktop stays
  listed.
- **OpenGL points and lines are one pixel wide.** Direct3D lines may
  differ from Microsoft's reference rasterizer in their last pixel.

## Known issues

- **A failed start shows Windows' 16-colour VGA driver for that start.**
  If you answer Windows' message with OK, OK and Yes, Windows switches to
  16 colours for good. The driver puts its last good mode back once at
  the next start, and if it fails again right after that, Windows stays
  in 16 colours. The way back is in `GUIDE.TXT` section 8, and `NVLOG`
  says why the last start failed. Please send that log when it happens.
- **Motorhead**: quit through the game's menus. Terminated in its main
  menu (End Task of the game hung, or a task killer), it can leave Windows
  at the game's 256-colour mode with the game's last picture on the
  screen, as Windows' DirectDraw helper ends with it. Windows runs on
  underneath: restart it from the keyboard (Ctrl+Esc, U, R, Enter). The
  next start of the game works.
- **Unreal Tournament with OpenGL**: dark flicker in single frames of the
  lightmaps (accepted for this release). To play it with OpenGL at 16
  bits, set the desktop to 16 bits first (the renderer takes the
  desktop's depth).
- **Return to Castle Wolfenstein** uses its own Glide-based driver
  instead of OpenGL when a Glide wrapper is installed; set
  `r_glIgnoreWicked3D 1` in its console.
- **Gamma after a mode change**: a DirectX 8 game that resets its device,
  or a DirectDraw game that changes the display mode while running, loses
  its gamma ramp until it sets it again.
- **3DMark2000**: its CPU test reports that it cannot run (seen in the
  virtual machine; the cause is not known).

## Tested on

- **A real PC**: Intel Core i3 540 on a Gigabyte GA-H55M-UD2H, 4 GB,
  Windows 98 SE with DirectX 9.0a, MSI GTS 250 1 GB
  ("card A"), a 1920x1080 screen with the desktop at 1024x768 centred.
- **A virtual machine**: Windows 98 SE with DirectX 9.0c under QEMU/KVM
  on Linux, with a second MSI GTS 250 1 GB ("card B", another BIOS
  version) passed through to
  it (Intel Core i5-3470 host), an EIZO EV2436W on DVI and analog, and a
  USB capture card as second screen.
- A fresh install from the kit on a clean Windows 98 SE (in the virtual
  machine), following the guide's steps exactly.

Results below are at 1024x768 in 32-bit colour with the driver's v-sync
off, unless noted. Scores depend on the CPU much more than on the card at
these settings. Details of every run: `docs/compat.md` and
`tests/games.md` in the repository.

| Program | API | Result |
| --- | --- | --- |
| 3DMark2001 SE | Direct3D 8.1 | all tests; 19981-20414 on the real PC, about 23,300 in the virtual machine; with forced 4x FSAA about 12,200 (virtual machine) |
| 3DMark2000 v1.1 | Direct3D 7 | all 20 default tests (not its CPU test, see known issues); 20318 (virtual machine, 1024x768x16) |
| Quake III Arena 1.11 and 1.32 | OpenGL | plays; `timedemo` `demo four` 298-300 fps on the real PC, 233-235 in the virtual machine; 30-minute loop clean |
| Quake 2 3.14 (3.20 executable) | OpenGL | plays in a window and full screen; `demo1` 382 fps on the real PC; 30-minute loop clean |
| Return to Castle Wolfenstein 1.0 | OpenGL | intro and first level, multiplayer loads a map; 30 minutes clean on the real PC |
| Unreal Tournament 2003 demo | Direct3D 8.1 and OpenGL | both renderers; fly-by Antalus 239 fps (Direct3D) and 197 fps (OpenGL) on the real PC; ten-minute OpenGL botmatch clean |
| Unreal Tournament (GOTY; 436 for OpenGL) | Direct3D and OpenGL | plays; intro fly-by 211 fps (Direct3D) and 217 fps (OpenGL) on the real PC |
| Max Payne 1.05 | Direct3D 8 | menus, intro, play; with 4x FSAA too |
| Max Payne 2 1.01 | Direct3D 8 level, with shaders | intro, cutscenes, play |
| Deus Ex 1.112fm | Direct3D 7 | loads and plays saved games |
| Motorhead (patch 3.1) | Direct3D 5 | plays with every light effect; 275 fps at 1024x768 |
| Sega Bass Fishing | Direct3D 6 | plays |
| Dink Smallwood 1.08 | DirectDraw, 8 bits | plays |
| DirectX 7.0a and 8.1 SDK samples | DirectDraw, Direct3D | all run but the overlay sample Mosquito (no overlays); two DX8.1 samples (VolumeTexture, RTPatch) offer only the reference rasterizer, since their features are not offered by the driver |
| Duke Nukem 3D (Atomic, 800x600 VESA) | MS-DOS | plays in a full-screen DOS box on both screens, no wrong frames, 82 % of the frames at 60 a second (see known limits) |
| Doom and Doom II | MS-DOS | play in a full-screen DOS box (played by hand on the real PC, judged by eye) |

## Reporting a problem

Use the project's issue tracker. What to send (the driver's log first
of all) is in the kit's `README.TXT` under "Reporting a problem"
(`install/README.md` in the repository).

## License

MIT (`LICENSE.TXT` in the kit, `LICENSE` in the repository). Parts
carried over from other projects keep their own notices: the 16-bit
display driver is a fork of vmdisp9x and boxv9x (`drv16/FORKED.md`);
`BENCH\LFBTEST.EXE` uses the DOS/32 Advanced DOS Extender
(`BENCH\DOS32A.TXT`).
