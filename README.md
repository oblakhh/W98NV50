# nv50-legacy

**A Windows 98 driver for the GeForce GTS 250.** NVIDIA never made one
for this card; nv50-legacy is written from scratch, so a GTS 250 can run
the games of the Windows 98 era: DirectX, OpenGL and DOS.

Version 0.9.0, a public beta. What's new, what was tested and what is
known not to work: [release notes](RELEASE-NOTES.md).

## What you get

- **The Windows desktop** at every resolution your screen offers,
  widescreen and flat panels included, and a **second screen** showing
  the same picture. Hardware cursor included.
- **DirectX games** up to DirectX 8.1: DirectDraw and Direct3D with
  hardware T&L and shaders.
- **OpenGL games** built on the Quake 2, Quake III and Unreal engines.
- **DOS games**, full screen or in a window.
- **Antialiasing and anisotropic filtering**, and a **"GeForce" page** in
  Display Properties for the screens, v-sync, a frame limit and fan speed.

## DOS games

DOS support was designed in from the start. In a full-screen DOS box both 
screens show the game, page-flipping works, no torn or wrong frames, and 
VESA games draw into fast video memory. Duke Nukem 3D at 800x600 runs at 
a full 60 frames a second most of the time. 
The details are in the [release notes](RELEASE-NOTES.md#dos-games).

## What you need

- A **GeForce GTS 250** with the G92b chip. Other cards are not supported;
  the 8800 GT is next on the [roadmap](docs/roadmap.md), not started.
- **Windows 98 Second Edition**, with DirectX 9.0c recommended.
- A CPU with **SSE2** (Pentium 4, Athlon 64 or later).

## Installing

Get the kit (`nv50-legacy-0.9.0.zip`), copy its `NVLEGACY` folder to
`C:\NVLEGACY`, and install the driver from Display Properties with *Have
Disk*. Step by step, with the BIOS settings and the way back to the
standard VGA driver: the kit's `README.TXT` and `GUIDE.TXT`
([install/README.md](install/README.md),
[install/BAREMETAL.md](install/BAREMETAL.md)).

## Tested with

3DMark2000, 3DMark2001 SE, Quake 2, Quake III Arena, Return to Castle
Wolfenstein, Unreal Tournament, the Unreal Tournament 2003 demo, Max
Payne 1 and 2, Deus Ex, Doom I and II, Duke Nukem 3D and others, on 
a real PC (Core i5-3470 on Q77 Board) and in a virtual machine. 
Results and known problems: [release notes](RELEASE-NOTES.md).

## Reporting a problem

Open an issue on the project's tracker. Include the driver log (run
`C:\NVLEGACY\NVLOG.EXE`, it writes `C:\NVLOG.TXT`), the line in the kit's
`VERSION.TXT`, your hardware and what you saw.

## License

MIT (see `LICENSE`). Code carried over from nouveau, Mesa, envytools and
vmdisp9x keeps its original notices; where every interface header comes
from is recorded in the `SOURCES.md` files and `drv16/FORKED.md`.
Files, folders and registry keys use the internal name `nvlegacy`
(`C:\NVLEGACY`, `HKLM\Software\nvlegacy`).

## For developers

### What is in the box

| Binary | Role | Toolchain |
| --- | --- | --- |
| `nv50core.vxd` | ring-0 GPU core: memory, channels, fences, interrupts, modesetting, fan, settings, log ring | Open Watcom |
| `nv50.drv` | 16-bit display driver for GDI, accelerated through the core | Open Watcom |
| `nv50hal.dll` | 32-bit DirectDraw and Direct3D HAL with its own shader compiler | MinGW |
| `nv50gl.dll` | the OpenGL installable client driver: a native GL 1.1 subset on the same core and shader compiler | MinGW |
| `nv50cpl.dll` | the "GeForce" page in Display Properties | MinGW |

The GPU core also builds as a Linux user-space tool (`nv50tool`) over
VFIO, which is how the hardware was brought up and how card-level tests
still run. The shader compiler and the OpenGL implementation build on
Linux too, with a CPU interpreter as their test oracle.

### Status

All phases and gates of the design are passed except gates 8.6 and 8.8,
which wait for their games ([docs/gates.md](docs/gates.md)): the desktop
with native modesetting, DirectDraw and Direct3D up to DirectX 8.1,
the driver tab, the stabilisation work (the HAL lock, crash protection,
the display recovery ladder, DOS boxes with the mini-VDD) and the OpenGL
ICD. It runs in the reference VM and on the test PC
([docs/reference-setup.md](docs/reference-setup.md)). OpenGL 1.4.0 is
complete on branch `gl14`, and branch `polish`, built on it, adds faster
read-backs and mipmap generation and tool fixes. Branch `taa`, built on
`polish`, adds transparency antialiasing: with 4x or 8x FSAA the edges
of alpha-tested cutouts (foliage, fences) are antialiased too, switched
by a checkbox on the GeForce page. None is merged into
`main` or pushed yet ([docs/roadmap.md](docs/roadmap.md) item 2). What comes next:
[docs/roadmap.md](docs/roadmap.md); open items:
[docs/open-points.md](docs/open-points.md).

The version lives in `core/include/nv50core/version.h`; every binary,
the INF and the kit take it from there (`docs/build.md`).

### Documentation

Start at [docs/README.md](docs/README.md). The main entries:

- [docs/architecture.md](docs/architecture.md): how the driver is built,
  component by component, and how a frame flows.
- [docs/design.md](docs/design.md): what the driver is, its design, phases and gates.
- [docs/build.md](docs/build.md), [docs/environment.md](docs/environment.md),
  [docs/testing.md](docs/testing.md), [docs/tools.md](docs/tools.md): building,
  the host and VM setup, the test procedures, every tool.
- [docs/hw/](docs/hw/README.md): what we know about the card, measured.
- [docs/ddi/](docs/ddi/README.md): what the Windows 9x runtime and DDI
  really do.
- [docs/compat.md](docs/compat.md): games, benchmarks and samples.
- [docs/roadmap.md](docs/roadmap.md), [docs/open-points.md](docs/open-points.md),
  [docs/history.md](docs/history.md) (timeline and decision log).
- [CONTRIBUTING.md](CONTRIBUTING.md): conventions and the rules that are
  not negotiable; [CLAUDE.md](CLAUDE.md) is the entry point for coding
  agents.

### Building

``` 
make && make test        # Linux side: core, shader compiler, OpenGL, nv50tool, tests
make win98               # drivers (needs Open Watcom 2 and MinGW-w64 i686)
make baremetal           # the install kit: install/out/nv50-legacy-<version>.zip
```

See `docs/build.md`.

## Acknowledgements

nv50-legacy stands on the work of these projects. Code carried over
from them keeps its original copyright notice.

- **nouveau**, the open-source Linux driver for NVIDIA cards: how the
  card is brought up, its display engine, its memory and channels
  ([Linux kernel, `drivers/gpu/drm/nouveau`](https://github.com/torvalds/linux/tree/master/drivers/gpu/drm/nouveau)).
- **Mesa**, whose nouveau driver documents the card's 3D engine and its
  shader instruction set ([gitlab.freedesktop.org/mesa/mesa](https://gitlab.freedesktop.org/mesa/mesa)).
- **envytools**, the reverse-engineered register database and the VBIOS
  tools ([github.com/envytools/envytools](https://github.com/envytools/envytools)).
- **vmdisp9x** by JHRobotics, the Windows 9x display driver our 16-bit
  display driver started from ([github.com/JHRobotics/vmdisp9x](https://github.com/JHRobotics/vmdisp9x)).

Used as references for interface facts (no code taken):
[vmhal9x](https://github.com/JHRobotics/vmhal9x),
[SoftGPU](https://github.com/JHRobotics/softgpu),
[ReactOS](https://github.com/reactos/reactos),
[Wine](https://gitlab.winehq.org/wine/wine), the MinGW-w64 headers and
Ralf Brown's Interrupt List. The drivers are built with
[Open Watcom](https://github.com/open-watcom/open-watcom-v2) and
[MinGW-w64](https://www.mingw-w64.org/).

## A note on AI

Most of the code and the documentation of nv50-legacy was written by AI
coding agents, directed by one person: in today's words, it was largely
"vibe coded". That is not the whole story, though. A lot of time and
effort went into testing and evaluation: every hardware fact was checked
against the card and written down with how it was measured, thousands of
automated checks run on Linux with every build, and on the card itself
and in Windows 98 with every change to the driver.
The games and benchmarks in the release notes were played and
compared by a person at the screen, on a real PC as well as in a virtual
machine, and every milestone was signed off only after that. Bugs
certainly remain. If you find one, please report it.
