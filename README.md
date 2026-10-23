# nvlegacy

A native Windows 98 SE display driver for the NVIDIA GeForce GTS 250 (G92b),
built from public documentation of the hardware (nouveau, Mesa, envytools)
and of the Windows 9x driver model.

Three binaries:

| Binary | Role | Toolchain |
| --- | --- | --- |
| `nv50core.vxd` | ring-0 GPU core: memory, channels, fences, interrupts, modeset | Open Watcom |
| `nv50.drv` | 16-bit display driver for GDI, accelerated through the core | Open Watcom |
| `nv50hal.dll` | 32-bit DirectDraw and Direct3D HAL (DX9 DDI), own shader compiler | MinGW |

The GPU core also builds as a Linux user-space tool (`nv50tool`) over VFIO,
which is how the hardware is brought up before any Windows code runs.

- Design: [docs/DESIGN.md](docs/DESIGN.md)
- Environment: [docs/SETUP.md](docs/SETUP.md)
- Agent instructions: [CLAUDE.md](CLAUDE.md)

## Status

Phase 0 (setup and reconnaissance). Nothing renders yet. See
`docs/hw/STATUS.md` for the phase gate log.

## Building the Linux side

    make && make test

## License

MIT. Code carried over from nouveau, Mesa and envytools keeps its original
copyright notices.
