# nvlegacy

A native Windows 98 SE display driver for the NVIDIA GeForce GTS 250
(G92b, NV92, Tesla generation), written from public documentation of the
hardware (nouveau, Mesa, envytools) and of the Windows 9x driver model.
It gives Windows 98 an accelerated desktop, DirectDraw, and Direct3D up to
the full DirectX 8.1 feature level (fixed function, hardware T&L, vertex
shaders 1.1, pixel shaders 1.1 to 1.4) on the DirectX 9.0c runtime, with
native modesetting, flat-panel scaling, clone mode, FSAA and a driver tab
in Display Properties.

## What is in the box

| Binary | Role | Toolchain |
| --- | --- | --- |
| `nv50core.vxd` | ring-0 GPU core: memory, channels, fences, interrupts, modesetting, fan, settings, log ring | Open Watcom |
| `nv50.drv` | 16-bit display driver for GDI, accelerated through the core | Open Watcom |
| `nv50hal.dll` | 32-bit DirectDraw and Direct3D HAL with its own shader compiler | MinGW |
| `nv50cpl.dll` | the "GeForce" page in Display Properties | MinGW |

The GPU core also builds as a Linux user-space tool (`nv50tool`) over
VFIO, which is how the hardware was brought up and how card-level tests
still run. The shader compiler builds on Linux too, with a CPU interpreter
as its test oracle.

## Status

Phases 0 to 6 of the plan are passed (`docs/roadmap.md`): the desktop,
DirectDraw and Direct3D run 3DMark2000, 3DMark2001 SE and a growing game
list in a Windows 98 SE VM with the card passed through. Native
modesetting and the driver tab are in use. The current track is
stabilisation and compatibility; OpenGL comes after it. Bare-metal
testing is ready to start (card A in the i3 PC since 2026-11-14). Open items: `docs/open-points.md`.

## Documentation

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

## Building

    make && make test        # Linux side: core, shader compiler, nv50tool, tests
    make win98               # drivers (needs Open Watcom 2 and MinGW-w64 i686)

See `docs/build.md`.

## License

MIT (see `LICENSE`). Code carried over from nouveau, Mesa, envytools and
vmdisp9x keeps its original copyright notices; the provenance of every
header written from interface facts is recorded in the `SOURCES.md` files
next to it and in `drv16/FORKED.md`.
