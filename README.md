# nv50-legacy

A native Windows 98 SE display driver for the NVIDIA GeForce GTS 250
(G92b), a card NVIDIA never made a Windows 98 driver for. Written from
scratch from public documentation of the hardware (nouveau, Mesa,
envytools) and of the Windows 9x driver model.

**Version 0.9.0, a public beta.** Release notes:
[RELEASE-NOTES.md](RELEASE-NOTES.md). Files, folders and registry keys
keep the project's internal name, nvlegacy (`C:\NVLEGACY`,
`HKLM\Software\nvlegacy`).

## For users

**What it does.** It gives Windows 98 SE an accelerated desktop at every
resolution your screen offers, with the driver setting the display modes
itself (flat-panel scaling, a second screen as a clone), DirectDraw,
Direct3D up to the full DirectX 8.1 level (hardware T&L, vertex shaders
1.1, pixel shaders 1.1 to 1.4) on the DirectX 9.0c runtime, an OpenGL
driver for Quake 2, Quake III Arena, Return to Castle Wolfenstein and the
Unreal engine games, antialiasing (FSAA) and anisotropic filtering, and a
"GeForce" page in Display Properties for the screens, v-sync, a frame
limit and the fan. MS-DOS boxes work full screen and in a window.

**The one supported card**: the GeForce GTS 250 with the G92b chip (PCI
ID `10DE:0615`). Other G92 cards, the GeForce 8800 GT among them, are not
supported yet; the 8800 GT is planned.

**Tested on**

- a real PC: Intel Core i3 540 on a Gigabyte GA-H55M-UD2H, 4 GB, Windows
  98 SE, an MSI GTS 250 1 GB;
- Windows 98 SE in a QEMU/KVM virtual machine on Linux with a second MSI
  GTS 250 1 GB passed through to it.

Games and benchmarks run on both: 3DMark2000 and 3DMark2001 SE, Quake 2,
Quake III Arena, Return to Castle Wolfenstein, Unreal Tournament and the
Unreal Tournament 2003 demo (Direct3D and OpenGL), Max Payne 1 and 2, Deus
Ex and others; the list with results and the known issues are in the
[release notes](RELEASE-NOTES.md).

**Requirements**: Windows 98 SE, DirectX 9.0c recommended, a CPU with
SSE2, the GTS 250 as the primary display in the BIOS.

**Installing**: build or download the kit, copy its `NVLEGACY` folder to
`C:\NVLEGACY` and install `NV50.INF` through Display Properties.
The kit's `README.TXT` ([install/README.md](install/README.md)) is the
starting point; the full guide with BIOS settings, the log, and the way
back to the VGA driver is `GUIDE.TXT` in the kit
([install/BAREMETAL.md](install/BAREMETAL.md)).

**Reporting a bug**: use the project's issue tracker, with the driver's
log (`C:\NVLEGACY\NVLOG.EXE` writes `C:\NVLOG.TXT`), the line in the
kit's `VERSION.TXT`, your hardware and what you saw.

**Licence**: MIT (see `LICENSE`). Code carried over from nouveau, Mesa,
envytools and vmdisp9x keeps its original copyright notices; the
provenance of every header written from interface facts is recorded in
the `SOURCES.md` files next to it and in `drv16/FORKED.md`.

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

Phases 0 to 6 and phase 8 of the plan are passed (`docs/roadmap.md`,
the gate log `docs/hw/STATUS.md`): the desktop, DirectDraw and Direct3D
up to DirectX 8.1 (phase 7, DirectX 9 shader models, was dropped), native
modesetting and the driver tab, the stabilisation track (the HAL lock,
crash protection, DOS boxes, the display recovery ladder), and OpenGL,
done for this release with gates 8.0-8.5, 8.7 and 8.9 passed (8.6 and
8.8 wait for their games). The driver runs in the VM and on bare metal
(the i3 540 PC since 2026-11-15). Open items: `docs/open-points.md`.

The version lives in `core/include/nv50core/version.h`; every binary,
the INF and the kit take it from there (`docs/build.md`).

### Documentation

Start at [docs/README.md](docs/README.md). The main entries:

- [docs/architecture.md](docs/architecture.md): how the driver is built,
  component by component, and how a frame flows.
- [docs/DESIGN.md](docs/DESIGN.md): the design and its decisions.
- [docs/build.md](docs/build.md), [docs/environment.md](docs/environment.md),
  [docs/testing.md](docs/testing.md), [docs/tools.md](docs/tools.md): building,
  the host and VM setup, the test procedures, every tool.
- [docs/hw/](docs/hw/README.md): what we know about the card, measured.
- [docs/ddi/](docs/ddi/README.md): what the Windows 9x runtime and DDI
  really do.
- [docs/compat.md](docs/compat.md): games, benchmarks and samples.
- [docs/roadmap.md](docs/roadmap.md), [docs/open-points.md](docs/open-points.md),
  [docs/history.md](docs/history.md).
- [CONTRIBUTING.md](CONTRIBUTING.md): conventions and the rules that are
  not negotiable; [CLAUDE.md](CLAUDE.md) is the entry point for coding
  agents.

### Building

    make && make test        # Linux side: core, shader compiler, OpenGL, nv50tool, tests
    make win98               # drivers (needs Open Watcom 2 and MinGW-w64 i686)
    make baremetal           # the install kit: install/out/nv50-legacy-<version>.zip

See `docs/build.md`.
