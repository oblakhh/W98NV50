# W98NV50: Windows 98 driver for GeForce 8, 9 and 200 series cards

W98NV50 is a graphics driver for Windows 98 Second Edition, written
from scratch for NVIDIA cards of the Tesla generation. It currently
works for selected cards with the G92 chip, such as the GeForce GTS 250,
the GeForce 8800 GT and the GeForce 9800 GT, with experimental support
for additional cards.

The driver gives games DirectDraw, Direct3D up to DirectX 8.1 and
OpenGL 1.4 - and it tries to behave well with DOS games running on
Windows.

The focus is on compatibility with older games from that era while
still delivering good performance.

The project is currently at beta stage, expect things to break.

Check out the
[release page](https://github.com/oblakhh/W98NV50/releases) for the
latest driver files.

## Why does it exist?

Many games of the Windows 98 years run best on Windows 98, and some
give trouble on anything newer. But NVIDIA's last Windows 98 driver
is from 2005 and ends with the GeForce 6 series, which is not much
for the later Windows XP games.

This driver aims at closing the gap. If your Windows XP PC has one of the
select GeForce cards (see "Supported cards"), it can start Windows 98 SE
as well and play the older games on the system they were made for.
The idea: one dual-boot system under the desk for your favourite titles
from 1995 up to around 2010 (ymmv).

Newer games often run well on both systems. For those, Windows XP with NVIDIA's
own driver has the edge: it uses the card's full speed and every feature.
The choice is yours.

## Features

- **The Windows desktop** at every resolution your screen offers,
  widescreen and flat panels included, accelerated, with a hardware
  cursor.
- **DirectX games** up to DirectX 8.1: DirectDraw, 8-bit palette modes
  included, and Direct3D with hardware T&L, vertex shaders 1.1 and
  pixel shaders 1.1 to 1.4.
- **OpenGL games** up to OpenGL 1.4, with S3TC texture compression and
  four texture units.
- **DOS games** in VGA and VESA modes, full screen or in a window. In a
  full-screen DOS box both screens show the game, page flipping works
  without torn or wrong frames, and VESA games run fast, Duke Nukem 3D
  in front of a mirror included.
- **Picture quality**: antialiasing (FSAA) up to 8x, transparency
  antialiasing for leaves and fences, anisotropic filtering up to 16x.
- **Compatibility** with early 3D engines: 16-bit render paths, table
  fog, 8-bit paletted textures and the oldest Direct3D interfaces.
- **Two screens**: the same picture on the second port, digital or
  analog, and GPU scaling for flat panels.
- **Control**: vsync options, a frame limiter and the fan speed, on the
  driver's own tabs in Display Properties or with `NVSET.EXE`. A game
  can have settings of its own.

**Not included and not planned**

Full DirectX 9 (Shader Model 2.0 and up) and OpenGL above 1.4.
Games that need these run just fine on Windows XP.

**Known limitations**

The driver runs every card at its boot clocks, the low clocks the
card starts with, not the faster 3D clocks NVIDIA's drivers switch
to. For Windows 98 gaming that is still plenty of power. Raising
the clocks is delicate and poorly documented, so we stay with what
is more than enough and enjoy a quiet, cool system. Switch to
Windows XP when you want the card at full blast.

Not there yet, but possible in the future: suspend and standby,
video overlays, TV output.

## Requirements

- **Windows 98 Second Edition.** Windows 98 first edition and Windows
  ME are untested.
- **One of the supported cards** below, as the PC's only display
  adapter, with onboard or processor graphics switched off in the BIOS.
- **A CPU with SSE2** (Pentium 4, Athlon 64 or later). The Direct3D and
  OpenGL drivers need it. Without it DirectDraw runs unaccelerated and
  Direct3D is not offered.
- **DirectX 9.0c** is recommended. The driver was tested with 9.0c and
  9.0a, and with nothing older.

## Supported cards

| Card            | PCI IDs | Chip | Clusters | Clocks (MHz)    | Since  | Status |
| --------------- | ------- | ---- | -------- | --------------- | ------ | ------ |
| GeForce GTS 250 | `10DE:0615` | G92b | 8        | 400 / 810 / 400 | 0.10.0 | tested |
| GeForce 8800 GT | `10DE:0611` | G92  | 7        | 400 / 810 / 500 | 0.11.0 | tested |
| GeForce 9800 GT | `10DE:0614` | G92  | 7        | 400 / 810 / 400 | 0.13.0 | tested |

- **Clusters** are the chip's shader clusters, the units that do the
  3D work.
- **Clocks** are core / shader / memory, as the driver runs the card.
  These are the clocks the card's BIOS starts it with. They are lower
  than the 3D clocks NVIDIA's drivers switch to (about 740 / 1840 /
  1100 on a GTS 250, 600 / 1500 / 900 on an 8800 GT and a 9800 GT).
  Every tested game ran at these clocks. Scenes that fill the screen many times
  over are slower than the card's full speed.
- **Since** is the first driver version which supported the card.
- **Tested** means: runs on a real PC, with the games in [GAMES.md](GAMES.md).

Other GeForce cards with the G92 chip (8800 GTS 512, 8800 GS, 9600
GSO, 9800 GTX and GTX+, GTS 240, GT 230, GT 330, and 8800 GT and 9800
GT boards with another ID) are not confirmed yet. The kit's
`TRY\NV50TRY.INF` offers the driver for them:
[INSTALL.md](INSTALL.md) section 10 says how to try one and what to
send us, whether it works or not.

If you want to help bring up a card,
[CONTRIBUTING.md](CONTRIBUTING.md) has a section "Add a graphics
card".

## Supported games

Tested with 3DMark2000 and 3DMark2001 SE, Quake 2, Quake III Arena,
Return to Castle Wolfenstein, Unreal Tournament, Max Payne 1 and 2,
Deus Ex, the Serious Sam demos, Doom, Duke Nukem 3D and many more.
[GAMES.md](GAMES.md) lists every tested game with what we know about
it, and tells you how to report one that is not on the list.

## Installing

Make a backup image of your Windows 98 disk first. If the screen stays
dark after the restart, that image is your fastest way back.

1. In the BIOS, make the card the first display and switch the onboard
   or processor graphics off.
2. Unzip the kit and copy its folder `W98NV50` to `C:\W98NV50` on the
   Windows 98 PC.
3. Right-click the desktop > Properties > Settings > Advanced... >
   Adapter > Change... > Next > "Display a list of all the drivers in a
   specific location..." > Next > Have Disk... > `C:\W98NV50` > OK.
4. Choose your card, then Next and Finish. Close the dialogs and let
   Windows restart.
5. Pick your resolution and colours in Display Properties > Settings.

[INSTALL.md](INSTALL.md) takes each step slowly, with the BIOS settings
and the first start. Windows copies these five files to
`C:\WINDOWS\SYSTEM`:

| File           | What it does                                        |
| -------------- | --------------------------------------------------- |
| `NV50CORE.VXD` | owns the card: memory, display modes, fan, the log  |
| `NV50.DRV`     | the display driver that draws the Windows desktop   |
| `NV50HAL.DLL`  | DirectDraw and Direct3D                             |
| `NV50GL.DLL`   | OpenGL                                              |
| `NV50CPL.DLL`  | the driver's three tabs in Display Properties       |

## Uninstalling

Change the display adapter back to "Standard PCI Graphics Adapter
(VGA)" in Display Properties > Settings > Advanced... > Adapter >
Change..., and restart. Then double-click `C:\W98NV50\REMOVE.REG` to
remove the driver's registry entries.
[TROUBLESHOOTING.md](TROUBLESHOOTING.md) "Removing the driver by hand"
has every step and the files to delete.

## Settings

The tabs Output, Games and GeForce in Display Properties > Settings >
Advanced... and the command-line program `NVSET.EXE` let you set the
screens, vsync, antialiasing, anisotropic filtering, the fan and more,
for all games or for one. [SETTINGS.md](SETTINGS.md) explains every
setting.

![The driver's three tabs: Output, Games and GeForce](docs/images/tabs.png)

## Troubleshooting

If the screen stays black: restart, hold F8, choose Safe mode,
double-click `C:\W98NV50\VGAMODE.REG` and restart. Windows then starts
on its own VGA driver. [TROUBLESHOOTING.md](TROUBLESHOOTING.md)
has this and every other known problem, the driver's log, the known
limits and how to report a problem.

## Helping out

Tell how your games run: a report takes a few minutes and needs
nothing but a PC with the driver ([GAMES.md](GAMES.md) "Report a
game"). If you want to fix bugs or add a card, the guide for
contributors shows you how to start:
https://github.com/oblakhh/W98NV50/blob/main/CONTRIBUTING.md

## Acknowledgements

W98NV50 stands on the work of others. Code carried over from them keeps
its original copyright notice.

- **nouveau**, the open-source Linux driver for NVIDIA cards: how the
  card is brought up, its display engine, its memory and channels
  (https://nouveau.freedesktop.org).
- **Mesa**, whose nouveau driver documents the card's 3D engine and
  its shader instruction set (https://mesa3d.org).
- **envytools**, the reverse-engineered register database and the
  VBIOS tools (https://github.com/envytools/envytools).
- **vmdisp9x** by JHRobotics, the Windows 9x display driver our 16-bit
  display driver started from (https://github.com/JHRobotics/vmdisp9x),
  and **boxv9x** by Michal Necasek, the driver vmdisp9x builds on.
- **Open Watcom V2**, which builds the VxD, the 16-bit display driver
  and the DOS programs, with the **DOS/32 Advanced DOS Extender** by
  Narech K. (https://github.com/open-watcom/open-watcom-v2), and
  **MinGW-w64**, which builds the 32-bit drivers and tools.
- **QEMU**, the virtual machine the driver is developed in.

Used as references for interface facts, with no code taken: vmhal9x
and SoftGPU by JHRobotics, ReactOS, Wine, the MinGW-w64 headers and
Ralf Brown's Interrupt List.

## License

W98NV50's own code and documents are under the MIT license
([LICENSE](LICENSE)).

- `NV50.DRV` contains code forked from **vmdisp9x** and **boxv9x**,
  under the MIT license. Their notices are `VMDISP9X.TXT` and
  `BOXV9X.TXT` in the kit.
- `NV50CORE.VXD` and `CARDINFO\NV50INFO.EXE` contain code ported from
  **nouveau**, under the MIT license. Its copyright notices are
  `NOUVEAU.TXT` in the kit.
- The register names and the shader simulator come from **envytools**,
  and parts follow **Mesa**'s nv50 driver, both under the MIT license.
  The files copied from these projects keep their headers.
- `NV50CORE.VXD`, `NV50.DRV` and the DOS programs in `BENCH\` and
  `CARDINFO\` contain parts of the **Open Watcom** C run-time library
  (in the two drivers only its integer arithmetic helpers), covered by
  the Sybase Open Watcom Public License 1.0. Its source is available
  under that license from https://github.com/open-watcom/open-watcom-v2.
- `BENCH\LFBTEST.EXE`, `BENCH\VBEPACE.EXE` and `CARDINFO\NV50INFO.EXE`
  contain the **DOS/32 Advanced DOS Extender**. This product uses
  DOS/32 Advanced DOS Extender technology. Its license and copyright
  notice are `BENCH\DOS32A.TXT` and `CARDINFO\DOS32A.TXT`.

## AI disclaimer

Most of the code and the documentation of W98NV50 was written by AI
coding agents, directed by one person. In today's words, it was largely
"vibe coded". That is not the whole story, though. Every hardware fact
was checked on the card. Thousands of automated checks run with every
build, and every change to the driver is tested on the card and in
Windows 98. The games in [GAMES.md](GAMES.md) were played and judged by
a person at the screen, on a real PC and in a virtual machine. Bugs
certainly remain. If you find one, please report it.

<!-- kit-end: install/baremetal.sh leaves this line and everything below out of README.TXT -->

## Building from source

You build on Linux with GNU make, gcc and python3. The Windows side
needs Open Watcom V2 and MinGW-w64:

```
make && make test        # the Linux side and its tests, no card needed
make win98               # the five driver files
make baremetal           # the install kit: install/out/W98NV50-<version>.zip
```

[CONTRIBUTING.md](CONTRIBUTING.md) is the way in for contributors, and
[docs/README.md](docs/README.md) is the map of the developer
documentation. The text files of the kit are this file and
[INSTALL.md](INSTALL.md), [GAMES.md](GAMES.md),
[SETTINGS.md](SETTINGS.md), [TROUBLESHOOTING.md](TROUBLESHOOTING.md)
and [RELEASE-NOTES.md](RELEASE-NOTES.md), as `README.TXT`,
`INSTALL.TXT`, `GAMES.TXT`, `SETTINGS.TXT`, `TROUBLE.TXT` and
`RELNOTES.TXT`.
