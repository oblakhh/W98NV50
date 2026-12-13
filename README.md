# W98NV50: a Windows 98 driver for the GeForce GTS 250

Your Windows 98 PC has a GeForce GTS 250, and NVIDIA made no Windows 98
driver for it. Without one, Windows 98 runs on the card only through a
VESA driver, which has no 3D. **W98NV50 is a Windows 98 driver for the
GTS 250, written from scratch**, so the card runs the games of the
Windows 98 era: DirectX, OpenGL and DOS.

Version 0.10.0, a beta. The [release notes](RELEASE-NOTES.md) tell you
what it brings and what it was tested with.

W98NV50 was made for a satisfying 3D gaming experience on Windows 98 on
platforms that were not meant to run that operating system, and it
opens the way to interesting multi-boot setups. The goal: games from the
Windows 95 years up to the late 2000s in a single rig, without giving up
performance or visual fidelity.

## At a glance

- **The Windows desktop** at every resolution your screen offers,
  widescreen and flat panels included, fully accelerated, with a
  hardware cursor.
- **DirectX games** up to DirectX 8.1: DirectDraw and Direct3D with
  hardware T&L and shaders up to Shader Model 1.4 (vertex shaders 1.1,
  pixel shaders 1.1 to 1.4).
- **OpenGL games** up to OpenGL 1.4, with S3TC texture compression and
  four texture units.
- **DOS games** in VGA and VESA modes (the card's BIOS offers VBE 3.0),
  full screen or in a window.
- **Visual quality and compatibility**: FSAA up to 8x, anisotropic
  filtering up to 16x, table fog, DirectDraw's 8-bit palette modes and
  transparency antialiasing (who likes jagged palm tree fronds...).
- **Versatile display output**: a cloned picture on the second port
  (hello, capture cards), GPU scaling for flat panels, vsync options and
  a frame limiter.
- **Control** through the driver's own page in Display Properties, the
  fan speed included.
- **Not included:** DirectX 9 shaders, OpenGL above 1.4, suspend and
  standby, video overlays, TV output. "Known limits" below has the
  details.

**Tested with** 3DMark2000, 3DMark2001 SE, Quake 2, Quake III Arena,
Return to Castle Wolfenstein, Unreal Tournament, the Unreal Tournament
2003 and 2004 demos, Max Payne 1 and 2, Deus Ex, the Serious Sam demos,
Doom and Doom II, Duke Nukem 3D, Comanche 3 and others, on a real PC
(Core i5-3470 on Q77 Board) and in a virtual machine. [docs/compat.md](docs/compat.md) has every run, the
PC it ran on, its results and the settings each game needed.

**What you need:**

- A **GeForce GTS 250** with the G92b chip, PCI ID `10DE:0615`. It was
  tested with two MSI GTS 250 1 GB boards. Other GTS 250 boards with
  this ID should work but are untried.
- Or a **GeForce 8800 GT**, PCI ID `10DE:0611`, the card on the
  [roadmap](docs/roadmap.md) now. The installer offers the driver for
  it, and it was tested with one 512 MB board in a virtual machine
  only. Other cards are not supported, the other G92 cards (GeForce
  8800 GTS 512, 9800 GT, 9800 GTX and GTX+) included, and the installer
  does not offer the driver for them.
- **Windows 98 Second Edition**, with DirectX 9.0c recommended (tested
  with 9.0c and 9.0a). Windows 98 first edition and Windows ME are
  untested.
- A CPU with **SSE2** (Pentium 4, Athlon 64 or later), which the
  Direct3D driver uses.
- The GTS 250 as the PC's **only display adapter**, with onboard or
  processor graphics switched off in the BIOS, and your screens on its
  two DVI-I ports, digital or analog (an analog monitor through a
  DVI-to-VGA adapter).
- A keyboard that works before Windows starts, for the F8 boot menu.

## Quick start

Before you start, make a backup image of your Windows 98 disk (see
"Keep a way back" below).

1. In the BIOS, make the GTS 250 the first display ("Init Display
   First: PEG" or similar) and switch the onboard or processor graphics
   off. `INSTALL.TXT` section 2 has the other settings worth a look.
2. Unzip `W98NV50-0.10.0.zip` on any computer and copy its folder
   `W98NV50` to `C:\W98NV50` on your Windows 98 PC, for example on a
   CD-R, a USB stick (with a USB storage driver) or a network share.
3. Right-click the desktop > Properties > Settings > Advanced... >
   Adapter > Change... > Next > "Display a list of all the drivers in a
   specific location..." > Next > Have Disk... > `C:\W98NV50` > OK.
4. Choose "NVIDIA GeForce GTS 250 (W98NV50)" (or "NVIDIA GeForce
   8800 GT (W98NV50)" for that card), then Next and Finish.
5. Close the adapter page and Display Properties. Windows asks to
   restart: Yes.
6. Pick your resolution and colours in Display Properties > Settings.
   The driver's own page is Settings > Advanced... > GeForce.

That's it. Have fun!

`INSTALL.TXT` in the kit ([INSTALL.md](INSTALL.md))
takes each step slowly: every dialog you may meet, the first start, the
driver's log and the way back to the standard VGA driver. To remove
W98NV50, follow its section 8.

## Keep a way back

**Make a backup image of your Windows 98 disk before you install.** If
the screen stays dark after the restart, that image is your fastest way
back. Without one, restart, hold F8 at "Starting Windows 98" and choose
Safe mode. There, double-click `C:\W98NV50\VGAMODE.REG` and restart.
Windows then starts on its own 16-colour VGA driver, with W98NV50 still
installed, so you can look around and try again. `INSTALL.TXT` section
8 has every way back, removing the driver included.

## Settings

### The GeForce page

Display Properties > Settings > Advanced... > **GeForce** has four
groups:

- **Display**: which port is the primary screen, the same picture on a
  second screen, how a flat panel shows smaller modes (centred, full
  screen, or full keeping the aspect ratio), and "Identify ports", which
  shows a big 1 or 2 on each screen for 3 seconds.
- **Direct3D and DirectDraw (full screen)**: vsync ("application",
  "always on", "always off"), a frame limit from 15 to 200 frames a
  second, anisotropic filtering up to 16x, antialiasing (FSAA) 2x, 4x
  or 8x, which applies to OpenGL games too, and transparency
  antialiasing.
- **Fan**: automatic by temperature, a fixed minimum speed, or left as
  the card's BIOS set it. The page shows the temperature and the fan.
- **About**: the driver's version, the card, its memory and the display
  mode.

A screen you plug in while Windows runs is found when you open the page,
and every few seconds while it stays open. With the second screen set
to the same picture, it shows the desktop at once. The desktop itself
stays on the screen Windows started on. To move it, choose the other
port as the primary. The settings are kept in
`HKEY_LOCAL_MACHINE\Software\W98NV50\nv50`.

Transparency antialiasing smooths the edges of cutouts inside textures,
such as leaves, fences and wire, which FSAA alone leaves jagged. It
needs 4x or 8x FSAA, forced on the page or chosen by the game, and it is
off until you tick it.

### NVSET

`C:\W98NV50\NVSET.EXE` sets the same from an MS-DOS Prompt window. A
few examples:

- `NVSET` shows every setting.
- `NVSET fsaa 4` forces 4x antialiasing, and `NVSET fsaa app` gives the
  choice back to the game.
- `NVSET taa on` turns transparency antialiasing on.
- `NVSET mode 800x600x16` sets the desktop's mode and keeps it, for
  games that take the desktop's colour depth.
- `NVSET rescan` looks at the ports again after you plugged a screen in
  or pulled one.
- `NVSET fan` shows the temperature and the fan.
- `NVSET reset` puts every setting back to its default.

### The switch files

Double-click one of these files in `C:\W98NV50`, answer Yes, and
restart Windows for it to take effect:

- `MINIVDD0.REG` turns off everything the driver does for full-screen
  DOS boxes. Try it when a DOS box misbehaves. `MINIVDD1.REG` puts
  every DOS-box switch back to its default.
- `DOSFLIP0.REG` turns off only the help for page-flipping DOS games.
- `DOSRETR0.REG` turns off only the longer retrace signal.
- `LFBWC0.REG` turns off the fast video memory for VESA DOS games, and
  `LFBWC1.REG` turns it on again.
- `LOGCOM1.REG` sends the driver's log to COM1 as well, for a
  null-modem cable (`INSTALL.TXT` section 7). `LOGAUTO.REG` goes back
  to normal.

### The VESA fallback

If the driver's own mode setting fails on your screen, add
`NativeDisplay=0` under `[display]` in `C:\WINDOWS\SYSTEM.INI` and
restart. The driver then leaves the display modes to the card's BIOS
(VESA modes) instead of setting them itself. Most of the acceleration
stays. Remove the line to go back. What the fallback cannot do is under
"Known limits".

## DOS games

DOS support also was a design goal. In a full-screen DOS box both
screens show the game, page flipping works without torn or wrong
frames, and VESA games draw into fast video memory.

A full-screen DOS box hands the screen to the card's own BIOS, the way
DOS games expect it. The driver prepares that hand-over and helps the
games while they run:

- **A clean switch and return.** The driver parks its display engine
  before the BIOS takes the screen and takes it back afterwards, with a
  second attempt if the first fails. OpenGL and Direct3D programs learn
  that the screen is gone, so nothing draws over the DOS picture.
- **Both screens show the game**, whichever port is the primary. The
  BIOS alone would show it on one screen only.
- **No torn or wrong frames.** The BIOS changes a page-flipping game's
  display position in three steps, and the display could catch it
  half-written, showing a frame from the wrong place. The driver writes
  the position in one step.
- **Fewer missed vertical retraces.** Under Windows a game can be paused
  just when the short retrace signal comes, and then it shows a frame
  twice. The driver makes the signal last about 0.4 ms instead of 0.1
  ms.
- **Fast video memory in VESA modes.** The PC's firmware leaves the
  memory a VESA game draws into uncached. The driver makes it
  write-combined, so a row of pixels is written in a fraction of the
  time.

Tested with Duke Nukem 3D at 800x600 on two screens, with no wrong frame
in thousands of page flips, and with Doom and Doom II, on a real PC.

Tips:

- **"DOS/16M error: [6] not enough memory to load program."** DOS/4GW
  games such as Duke Nukem 3D stop with this on a PC with a lot of
  memory. Right-click the game's program or shortcut > Properties >
  Memory, and set the DPMI memory from Auto to a fixed size, such as
  16384 or 32768. This happens without the driver too.
- **A DOS box that misbehaves**: the switch files under "Settings" turn
  the driver's help off part by part.
- **The second screen shows no DOS picture**: make the other port the
  primary on the GeForce page, and please send a report with the log.
- The kit's `BENCH` folder has the DOS test programs the driver's DOS
  help was measured with, `VBEPACE.EXE` and `LFBTEST.EXE` (`INSTALL.TXT`
  section 6 says how to run them).

## Game tips

- **Unreal Tournament with OpenGL** takes the desktop's colour depth. To
  play it at 16 bits, set the desktop to 16 bits first, for example
  with `NVSET mode 1024x768x16`. Its lightmaps show a dark flicker in
  single frames, which is the game's own.
- **Return to Castle Wolfenstein** uses its own Glide-based driver
  instead of OpenGL when a Glide wrapper is installed. Type
  `r_glIgnoreWicked3D 1` in its console.
- **Soldier of Fortune II** draws antialiased by itself with
  `r_ext_multisample 4` in its console, without the GeForce page.
- **Motorhead**: quit through the game's menus. If you end it from its
  main menu with End Task or a task killer, Windows stays at the game's
  256-colour mode with its last picture, because Windows' DirectDraw
  helper ends with it. Windows still runs underneath: restart it from
  the keyboard (Ctrl+Esc, U, R, Enter). The game starts normally next
  time.
- **3DMark2000**'s CPU test reports that it cannot run (seen in the
  virtual machine, the cause is not known). Its other tests run.

## Troubleshooting

### Windows comes up in 640x480 with 16 colours

The driver failed to start, and Windows runs its own VGA driver for
that start. If you answered Windows' message with OK, OK and Yes,
Windows switched to 16 colours for good. The driver puts its last good
mode back once at the next start. If it fails again right after that,
Windows stays in 16 colours. Run `C:\W98NV50\NVLOG` first: the top of
its file says why the start failed. `INSTALL.TXT` section 8 brings the
driver back. Please send that log.

### The screen stays black, or Windows hangs while starting

Start in Safe mode with F8 and use `VGAMODE.REG` ("Keep a way back").
`INSTALL.TXT` section 8 also has the VESA fallback to try next.

### Have Disk does not offer the driver

The driver knows only the PCI IDs `10DE:0615` (the GTS 250) and
`10DE:0611` (the 8800 GT). Please report your card's ID (`INSTALL.TXT`
section 4 says where to find it).

### The desktop is slow

The driver could not make the card's memory write-combined. The log
line `bar1: write-combining ...` says what happened (`INSTALL.TXT`
section 10).

### USB devices show a yellow mark, or Windows hangs with a PCI card in

Windows may keep serial ports that the BIOS has switched off, and their
IRQs then collide with other devices. `INSTALL.TXT` section 2 shows how
to remove them.

### The log shows failed allocations

On a PC with more than 512 MB of memory, try `MaxPhysPage=20000` under
`[386Enh]` in `C:\WINDOWS\SYSTEM.INI` (`INSTALL.TXT` section 10).

### A DOS game stops with "DOS/16M error: [6]"

Set the DOS box's DPMI memory to a fixed size ("DOS games").

### The second screen shows no DOS picture

Make the other port the primary on the GeForce page ("DOS games").

### OpenGL fails after a DOS box on the VESA fallback

With `NativeDisplay=0`, an OpenGL program started after a full-screen
DOS box may fail to start (seen in the virtual machine). The cause is
not found yet. If you meet it, please send the log.

## Known limits

- **Direct3D ends at the DirectX 8.1 level** (vertex shaders 1.1, pixel
  shaders 1.1 to 1.4). Games that need DirectX 9 shaders, such as
  3DMark03's main tests, Far Cry or Half-Life 2, do not run. DirectX 9
  programs that can do without them are untested.
- **The card runs at its BIOS's start-up clocks** (core 400 MHz, shader
  810 MHz, memory 400 MHz), not at the higher 3D clocks NVIDIA's own
  drivers switch to. Every tested game is fast at these clocks, but
  fill-rate-heavy scenes are slower than the card's full speed. Raising
  the clocks is not planned.
- **OpenGL stops at 1.4**: no OpenGL 1.5 or 2.0, no shaders, no
  accumulation buffer and no colour-index mode.
- **Transparency antialiasing needs 4x or 8x FSAA** and works on
  alpha-tested cutouts. Cutouts a game blends stay as they are.
- **Direct3D with software vertex processing and FSAA**: polygons that
  cover the screen's top row and left column lose some of their samples
  there, so those pixels show part of the background. Hardware vertex
  processing is not affected.
- **No suspend or standby.** After Windows' Standby or the BIOS's
  suspend to RAM the screen most likely stays dark, since the driver has
  no resume path. Monitor power saving, the screen switching off after
  some minutes, is fine.
- **No video overlays.** Video players fall back to their other output
  methods.
- **Programs see at most 256 MB of video memory**, which is what many
  Windows 98 games expect. The driver itself uses all of the card's
  memory.
- **No TV output**, and no sound over HDMI (the tested boards have
  none).
- **A screen without EDID** (an old analog monitor, some switch boxes)
  gets at most 1024x768 at 60 Hz, and it stays listed when you pull it
  while it shows the desktop. A digital screen's refresh list shows only
  "Optimal" and "Adapter default", since it runs at its own timing.
- **The VESA fallback** leaves the display to the card's BIOS: no
  flat-panel scaling choice and no gamma. After a full-screen DOS box
  the BIOS offers no mode above 800x600 (on the tested cards), so with a
  larger desktop you see only its top-left part until Windows restarts.
- **Full-screen DOS boxes are the card's BIOS's.** On the tested digital
  screens the BIOS shows every DOS mode in a 640x480 picture at 60 Hz,
  and an 800x600 game is scaled down into it. Pixels a game writes down
  a column, like Duke Nukem 3D's walls, cost one trip to the card each,
  so very busy scenes can drop to 30 frames a second for a moment.
- **The primary screen is the one Windows started on.** A screen you
  plug in later becomes the second screen. You can make it the primary
  on the GeForce page, or the usual rule chooses at the next start.
- **Gamma ramps**: a game's ramp lasts through its own mode changes and
  ends with the game, when the desktop gets its normal colours back. A
  ramp set by a program that uses neither DirectX nor OpenGL, such as a
  monitor calibration loader, lasts until the next change of the display
  mode.
- **Direct3D lines** may differ from Microsoft's reference rasterizer in
  their last pixel.
- **`NV50CORE.VXD` has no Version tab** in Explorer. Its version is in
  the GeForce page's About box and in the log.

Things that are still unsolved are listed in
[docs/open-points.md](docs/open-points.md).

## How it works

W98NV50 is five files. `NV50CORE.VXD` loads when Windows starts and owns
the card: its memory, its command channels, its display engine, its fan
and the driver's log. `NV50.DRV` is the display driver Windows draws the
desktop with, and it hands its drawing to the card. `NV50HAL.DLL` is the
DirectDraw and Direct3D driver, with its own compiler that turns
Direct3D's shaders and fixed-function state into the card's programs.
`NV50GL.DLL` is the OpenGL driver on the same core and compiler, and
`NV50CPL.DLL` is the GeForce page.

The driver programs the card natively, from what the open-source
nouveau driver documents about it, and sets the display modes itself
instead of asking the card's VESA BIOS. The card runs at the clocks its
BIOS starts it with. If you want to know more,
[docs/design.md](docs/design.md) and
[docs/architecture.md](docs/architecture.md) explain all of it.

## Reporting a problem

Use the project's issue tracker. Reports from other PCs, cards and
games are welcome, good news included. It helps a lot if you send:

- the driver's log: run `C:\W98NV50\NVLOG.EXE` before you restart. It
  writes `C:\NVLOG.TXT` (`INSTALL.TXT` section 6 has more, also for
  hangs),
- the line in `VERSION.TXT`,
- your board, CPU, memory, the DirectX version, your screens and how
  they are connected,
- what you did and what you saw (a photo of the screen helps).

## Licenses

W98NV50's own code and documents are under the MIT license
([LICENSE](LICENSE), `LICENSE.TXT` in the kit). Every commit in the
repository is under the MIT license of its own LICENSE file, and older
commits name the contributors by the project's former names.

- `NV50.DRV` contains code forked from **vmdisp9x** by JHRobotics and
  **boxv9x** by Michal Necasek and Philip Kelley, under the MIT license.
  Their notices are `VMDISP9X.TXT` and `BOXV9X.TXT` in the kit
  ([drv16/FORKED.md](drv16/FORKED.md)).
- `NV50CORE.VXD` contains code ported from **nouveau**, the Linux driver
  for NVIDIA cards, under the MIT license. Its copyright notices are
  `NOUVEAU.TXT` in the kit ([core/LICENSE.nouveau](core/LICENSE.nouveau)).
- The register names and the shader simulator come from **envytools**,
  and parts follow **Mesa**'s nv50 driver, both under the MIT license.
  envytools' notices are in the repository
  ([core/hw/gen/rnndb/COPYING](core/hw/gen/rnndb/COPYING),
  [shader/backend/nv50/sim/nvhw/COPYING](shader/backend/nv50/sim/nvhw/COPYING)),
  and the files copied from these projects keep their headers.
- `NV50CORE.VXD`, `NV50.DRV` and the DOS programs in `BENCH\` contain
  parts of the **Open Watcom** C run-time library (in the two drivers
  only its integer arithmetic helpers), covered by the Sybase Open
  Watcom Public License 1.0. Its source is available under that license
  from https://github.com/open-watcom/open-watcom-v2.
- `BENCH\LFBTEST.EXE` and `BENCH\VBEPACE.EXE` contain the **DOS/32
  Advanced DOS Extender**. This product uses DOS/32 Advanced DOS
  Extender technology. Its license and copyright notice are
  `BENCH\DOS32A.TXT`.

<!-- kit-end: install/baremetal.sh leaves this line and everything below out of README.TXT -->

## For developers

### What is in the box

| Binary | Role | Toolchain |
| --- | --- | --- |
| `nv50core.vxd` | ring-0 GPU core: memory, channels, fences, interrupts, modesetting, fan, settings, log ring | Open Watcom |
| `nv50.drv` | 16-bit display driver for GDI, accelerated through the core | Open Watcom |
| `nv50hal.dll` | 32-bit DirectDraw and Direct3D HAL with its own shader compiler | MinGW |
| `nv50gl.dll` | the OpenGL installable client driver: a native OpenGL 1.4 on the same core and shader compiler | MinGW |
| `nv50cpl.dll` | the "GeForce" page in Display Properties | MinGW |

The GPU core also builds as a Linux user-space tool (`nv50tool`) over
VFIO, which is how the hardware was brought up and how the card-level
tests run. The shader compiler and the OpenGL implementation build on
Linux too, with a CPU interpreter as their test oracle. The version
lives in `core/include/nv50core/version.h`, and every binary, the INF
and the kit take it from there ([docs/build.md](docs/build.md) "The
version").

### Building

You build on Linux with GNU make, gcc and python3. The Windows side
needs Open Watcom V2 (in `/opt/watcom`, or `WATCOM=`) and MinGW-w64
(`i686-w64-mingw32-gcc`):

```
make && make test        # Linux side: core, shader compiler, OpenGL, nv50tool, tests
make win98               # the drivers (Open Watcom 2 and MinGW-w64 i686)
make baremetal           # the install kit: install/out/W98NV50-<version>.zip
```

[docs/build.md](docs/build.md) has every target, what it needs and the
cross-checks against the reference sources.

### Testing

`make test` needs nothing but gcc, make and python3. It skips the Open
Watcom and MinGW checks when those are not installed. The card-level
tests need the card on vfio-pci in a Linux host (`make hw-test`,
[docs/testing.md](docs/testing.md) section 2). The guest test programs
run in a Windows 98 VM with the card passed through
([docs/environment.md](docs/environment.md) section 5, docs/testing.md
section 3), and docs/testing.md section 7 covers a PC with the kit.
Before you touch a card, read [docs/environment.md](docs/environment.md).

### Contributing

Changes are welcome. [CONTRIBUTING.md](CONTRIBUTING.md) tells you what
the code relies on, how to work on the card, what to test before a
change goes in and how the documents are written.
[CLAUDE.md](CLAUDE.md) is the entry point for coding agents.

### Documentation

Start at [docs/README.md](docs/README.md). Its
["First hour"](docs/README.md#first-hour) section says what to read and
run first with no card, with the card in a Linux host, with the VM and
with a PC. The main entries:

| Document | What you find there |
| --- | --- |
| [docs/design.md](docs/design.md) | what the driver is and why: goals and scope, the parts, the phases and gates, the implementation directions, the risks |
| [docs/architecture.md](docs/architecture.md) | how the driver is built, component by component, and how a frame flows |
| [docs/build.md](docs/build.md), [docs/toolchain.md](docs/toolchain.md) | the build targets and what each needs, what is proven about Open Watcom and MinGW |
| [docs/environment.md](docs/environment.md), [docs/testing.md](docs/testing.md), [docs/tools.md](docs/tools.md) | setting up a host, the VM and a PC, the test procedures and their results, every tool |
| [docs/hw/](docs/hw/README.md) | what we know about the card, measured |
| [docs/ddi/](docs/ddi/README.md) | what the Windows 9x runtime and DDI really do |
| [docs/compat.md](docs/compat.md) | the games, benchmarks and samples, and how each runs |
| [docs/gates.md](docs/gates.md), [docs/roadmap.md](docs/roadmap.md), [docs/open-points.md](docs/open-points.md) | what passed, what comes next, what is still open |
| [docs/history.md](docs/history.md) | the timeline and the decision log |

Every code folder has a `README.md` with its files and how to build,
use and test them.

### Repository layout

| Path | What |
| --- | --- |
| `core/` | the GPU core in portable C (GCC and Open Watcom), with its register headers and VBIOS parser |
| `vxd/`, `drv16/` | `nv50core.vxd` and `nv50.drv` (Open Watcom) |
| `hal32/`, `shader/`, `pushbuf/` | the DirectDraw and Direct3D HAL, the shader compiler, the pushbuffer encoder |
| `gl/`, `gl32/` | the OpenGL implementation and its Windows shell, `nv50gl.dll` |
| `tab32/` | `nv50cpl.dll`, the GeForce page |
| `install/` | the kit's script, its batch and registry files |
| `tests/`, `tools/` | the game and sample lists, the Linux, VM, Windows 98 and DOS tools |
| `docs/` | the documentation (the table above) |

[docs/architecture.md](docs/architecture.md) section 14 has the whole
tree.

## Acknowledgements

W98NV50 stands on the work of others. Code carried over from them keeps
its original copyright notice.

- **nouveau**, the open-source Linux driver for NVIDIA cards: how the
  card is brought up, its display engine, its memory and channels
  ([Linux kernel, `drivers/gpu/drm/nouveau`](https://github.com/torvalds/linux/tree/master/drivers/gpu/drm/nouveau)).
- **Mesa**, whose nouveau driver documents the card's 3D engine and its
  shader instruction set ([gitlab.freedesktop.org/mesa/mesa](https://gitlab.freedesktop.org/mesa/mesa)).
- **envytools**, the reverse-engineered register database and the VBIOS
  tools ([github.com/envytools/envytools](https://github.com/envytools/envytools)).
- **vmdisp9x** by JHRobotics, the Windows 9x display driver our 16-bit
  display driver started from ([github.com/JHRobotics/vmdisp9x](https://github.com/JHRobotics/vmdisp9x)),
  and **boxv9x** by Michal Necasek, the driver vmdisp9x builds on
  ([os2museum.com](http://www.os2museum.com/wp/windows-9x-video-minidriver-hd/)).
- **Open Watcom V2**, which builds the VxD, the 16-bit display driver
  and the DOS programs, and ships the **DOS/32 Advanced DOS Extender** by
  Narech K. that two of them bind in
  ([github.com/open-watcom/open-watcom-v2](https://github.com/open-watcom/open-watcom-v2)),
  and **MinGW-w64**, which builds the 32-bit drivers and tools
  ([mingw-w64.org](https://www.mingw-w64.org/)).
- **QEMU**, the Windows 98 VM the card is passed through to
  ([qemu.org](https://www.qemu.org/)).

Used as references for interface facts (no code taken):
[vmhal9x](https://github.com/JHRobotics/vmhal9x),
[SoftGPU](https://github.com/JHRobotics/softgpu),
[ReactOS](https://github.com/reactos/reactos),
[Wine](https://gitlab.winehq.org/wine/wine), the MinGW-w64 headers and
Ralf Brown's Interrupt List. Where every interface header comes from is
recorded in the `SOURCES.md` files and `drv16/FORKED.md`.

## A note on AI

Most of the code and the documentation of W98NV50 was written by AI
coding agents, directed by one person. In today's words, it was largely
"vibe coded". That is not the whole story, though. Every hardware fact
was checked on the card and written down with how it was measured.
Thousands of automated checks run on Linux with every build, and every
change to the driver is tested on the card and in Windows 98. The games
and benchmarks in the release notes were played and compared by a person
at the screen, on a real PC and in a virtual machine, and every
milestone was signed off only after that. Bugs certainly remain. If you
find one, please report it.
